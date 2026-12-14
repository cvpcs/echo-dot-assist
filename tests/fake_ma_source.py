#!/usr/bin/env python3
"""Streams this Echo's Line In to Music Assistant's side of Sendspin - the source@v1 role, played through the reference
server library in strict mode (a deviation the library would only log in Music Assistant closes the connection here).

What it follows: the hello that offers the role and its line_sense feature, the signal report a line-in autostart keys
off, what the server's start and stop commands set going, and what arrives on the wire: pcm at the jack's own rate, in
chunks of at most 150 ms, stamped with the server's clock so the other rooms can line this Echo up with themselves.  The
input is a file (HASSMIC_FAKE_LINE) that runs out (HASSMIC_FAKE_LINE_ONCE): a record ending is half of what a turntable
needs, since it is what makes the Echo say "absent" again.

Music Assistant reads this through providers/sendspin/sources.py, which wants 2.11 or newer; and only a spec 1.0 server
is offered the role at all, so there is no --legacy part here (tests/fake_ma_sendspin.py has the older wire, whose
library knows nothing of sources).

    tests/run.py line-source          or: .venv/bin/python tests/fake_ma_source.py [-v]
"""
import asyncio, logging, os, subprocess, sys, tempfile, time, traceback

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tests"))

import numpy as np
from aiosendspin.noise import Identity, InMemoryServerPairingStore
from aiosendspin.server import SendspinServer, ClientAddedEvent
from aiosendspin.models.types import SignalState
from aiosendspin.server.roles.source.events import (SourceSignalChangedEvent, SourceStreamEndedEvent,
                                                   SourceStreamStartedEvent)
from webclient import wait_port

PORT = 17400                                       # the Echo's Sendspin port, which the server dials
SERVER, HTTP = 17401, 17402
RATE, CHS = 48000, 2                               # what the Amp's jack gives, and what we stream unchanged
TONE_HZ, TONE_S, TONE_LEVEL = 440.0, 8.0, 0.25     # long enough to start on, run for a while, and run out of


def check(cond, what):
    if cond: print("  ok:", what)
    else: print("  FAIL:", what); check.failed = True
check.failed = False


def median(xs):
    xs = sorted(xs); n = len(xs)
    return xs[n // 2] if n % 2 else (xs[n // 2 - 1] + xs[n // 2]) / 2


async def until(pred, secs=15.0):
    t0 = time.monotonic()
    while True:
        r = pred()
        if r or time.monotonic() - t0 >= secs: return r
        await asyncio.sleep(0.05)


def echo(state, env, web=0, logname="log"):
    """a hassmic-host with Sendspin on PORT, its log in state/log; no push updates, arbitration or page"""
    path = os.path.join(state, logname); open(path, "w").close(); log = open(path, "a")
    proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-p", str(HTTP), "-z", str(PORT), "-L", "-o", "0", "-a", "0", "-W", str(web)],
                            env=env, stderr=log)
    wait_port(PORT, HTTP)
    def text():
        with open(path) as f: return f.read()
    return proc, text


def write_line(path, secs=TONE_S):
    """the record on the jack: a 440 Hz tone on both channels at a preamp's level (-13 dBFS: well above the line-sense
    threshold, well below clipping), ending where the file does"""
    t = np.arange(int(RATE * secs), dtype=np.float64) / RATE
    tone = (TONE_LEVEL * 32767 * np.sin(2 * np.pi * TONE_HZ * t)).astype("<i2")
    np.repeat(tone[:, None], CHS, axis=1).tofile(path)


def size_of(path):
    return os.path.getsize(path) if os.path.exists(path) else 0


async def grew(path, secs=1.0):
    """how many bytes this file gained in the next `secs`: whether something is being written to it at all"""
    a = size_of(path)
    await asyncio.sleep(secs)
    return size_of(path) - a


def server_of(loop):
    return SendspinServer(loop, Identity.generate(), "fake-ma", pairing_store=InMemoryServerPairingStore(),
                          allow_noncompliant_clients=False)


async def connect(server, added):
    await server.start_server(port=SERVER, discover_clients=False)
    server.connect_to_client(f"ws://127.0.0.1:{PORT}/sendspin", retry_initial_connection=True, retry_indefinitely=True)
    cid = await asyncio.wait_for(added.get(), 20)
    return server.get_client(cid)


def role_ids(client):
    return sorted(r.role_id for r in client.active_roles)


async def streamed(env, state):
    """the whole session: the jack present, a stream asked for and checked chunk by chunk, stopped again, then the record
    running out and the Echo saying so"""
    write_line(os.path.join(state, "line.raw"))
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    with open(os.path.join(state, "config"), "w") as c: c.write("line_in_source=on\n")
    mon = os.path.join(state, "line-out.raw")            # this Echo's own speakers (linemon.c): the room's copy of the jack
    env = dict(env, HASSMIC_FAKE_LINE=os.path.join(state, "line.raw") + f":{RATE}:{CHS}", HASSMIC_FAKE_LINE_ONCE="1",
               HASSMIC_MUSIC=os.path.join(state, "music.raw"), HASSMIC_FAKE_LINE_OUT=mon)
    proc, log = echo(state, env)
    server = server_of(asyncio.get_running_loop())
    added = asyncio.Queue()
    server.add_event_listener(lambda _s, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    try:
        client = await connect(server, added)
        check("source@v1" in (client.info.supported_roles or []), f"the hello offers the source role: {sorted(client.info.supported_roles)}")
        check(await until(lambda: "offering Line In as a source" in log()), "and says what it offers, with the line_sense feature")

        seen = []                                # the source events from now on, of every kind
        client.add_event_listener(lambda _c, e: isinstance(e, (SourceSignalChangedEvent, SourceStreamStartedEvent,
                                                               SourceStreamEndedEvent)) and seen.append(e))
        check(client.role("source@v1") is None, "no role before the operator approves the unpaired Echo")
        await server.trust_unpaired(client.client_id)
        await until(lambda: client.role("player@v1") is not None)
        # an Echo's microphones are one thing, its line-in another: a server only streams what it was approved to stream
        check(client.role("source@v1") is None, f"approved for playback, it plays but does not stream: {role_ids(client)}")
        await server.trust_unpaired(client.client_id, approved_roles={"source"})
        await until(lambda: client.role("source@v1") is not None)
        src = client.role("source@v1")
        check(src is not None, f"approved for its input too, the source role activates: {role_ids(client)}")

        # the signal a line-in autostart waits for: by level of what it read, held 200 ms coming up - and no audio has
        # left the Echo at this point, which is the whole reason the feature is worth its few bytes
        check(await until(lambda: any(getattr(e, "signal", None) == SignalState.PRESENT for e in seen), 8),
              "reports the jack present while the record plays")
        check(await until(lambda: src.can_start, 8), "and will let the server ask for the audio")

        # and the room hears it all the meanwhile: watching this Echo's own jack (line_in_monitor, linemon.c) is not the
        # owner's leave-out to hand it to other rooms - two readers of one recorder, since Fire OS lets no second recorder
        # be opened for this source at all (linecap.h)
        check(await until(lambda: "line monitor:" in log(), 8), "this Echo plays the same jack through its own speakers beside it")
        heard = await grew(mon, 1.0)
        check(heard > RATE * CHS * 2 // 2, f"and audio is moving there too: {heard} bytes of it in a second")

        started = asyncio.Queue()
        client.add_event_listener(lambda _c, e: isinstance(e, SourceStreamStartedEvent) and started.put_nowait(e))
        heard_at_start = size_of(mon)                      # the room's copy is asked to stand down with this request
        src.request_start()
        check(await until(lambda: "Line In asked for by the server" in log(), 8), "the start command reaches the line's thread")
        ev = await asyncio.wait_for(started.get(), 8)
        fmt = ev.audio_format
        check((fmt.sample_rate, fmt.bit_depth, fmt.channels) == (RATE, 16, CHS),
              f"client-stream/start announces the jack unchanged: {fmt.sample_rate} Hz, {fmt.channels} ch, {fmt.bit_depth} bit")
        check(await until(lambda: f"Line In out: {RATE} Hz, {CHS} channels, pcm" in log()), "and in its log too")

        await chunks(ev.handle, src, log, server)          # what arrives, chunk by chunk, then the server's stop

        # one jack, one listener at a time: while a server was taking this audio out of the house, the room's own copy kept
        # shut (linemon.c stands aside for sendspin_line_live), and it came back when the server let go
        check("line monitor: quiet" in log(), "while that stream ran, this Echo's own speakers stood down")
        gave = size_of(mon) - heard_at_start
        check(gave < RATE * CHS // 2,                    # under a quarter of a second's bytes: 48000 of 192000 a second
              f"...and nothing reached them meanwhile ({gave} bytes over the whole stream)")
        check(await until(lambda: log().count("out through this Echo") >= 2, 8),
              "the server let go: what is on the jack is heard in this room again")

        await quiet_line(src, seen, log)                   # the record runs out: the jack reads absent again
    finally:
        if proc.poll() is None: proc.kill()
        await server.stop_server()


async def chunks(handle, src, log, server):
    """three seconds of the stream, checked as a server that plays it in other rooms would: whole frames within what a
    server takes, stamps that move with the audio and lie near the moment their first sample was captured, and the tone
    itself - then the stop command, which ends it on both sides"""
    got = []                                   # (pcm, stamp on the server's clock, the server's clock as it landed)
    t_end = time.monotonic() + 3.0
    while time.monotonic() < t_end:
        try: pcm, ts = await asyncio.wait_for(handle.__anext__(), 3)
        except StopAsyncIteration: break
        got.append((pcm, ts, server.clock.now_us()))
    frame = CHS * 2
    seconds = sum(len(p) for p, _, _ in got) / (RATE * frame)
    check(len(got) >= 40 and seconds > 2.0, f"received {len(got)} chunks, {seconds:.2f} s of the record")

    ms = [len(p) / frame * 1000 / RATE for p, _, _ in got]
    check(all(len(p) % frame == 0 for p, _, _ in got), f"every chunk a whole number of frames ({sorted({len(p) for p, _, _ in got})} bytes)")
    check(max(ms) <= 150, f"no chunk over the 150 ms a server takes: longest {max(ms):.0f} ms")
    check(median(ms) < 26, f"a chunk every 25 ms, as Music Assistant's own bridge asks: median {median(ms):.1f} ms")

    stamps = [t for _, t, _ in got]
    deltas = [(b - a) / 1000 for a, b in zip(stamps, stamps[1:])]
    gaps = [(y - x) / 1000 for (_, _, x), (_, _, y) in zip(got, got[1:])]
    check(min(deltas) > -5, "the stamps never step back")
    check(abs(median(deltas) - median(ms)) < 4, f"they move with the audio: {median(deltas):.1f} ms a chunk of {median(ms):.1f} ms")
    check(max(gaps) < 200, f"and they keep coming while it plays: longest gap {max(gaps):.0f} ms")

    # Past-looking on purpose: a chunk carries the time, on the server's clock, of when its first sample was captured -
    # Music Assistant would rather drop capture older than half a second than play it late in every room at once.  That
    # clock is CLOCK_MONOTONIC_RAW (clock.py), so it is asked of the server itself: this process's monotonic sat 9.7 s
    # away from raw on the machine these numbers were first read on, from NTP slewing alone.
    late = [r - t for _, t, r in got]
    check(0 < median(late) < 600000, f"stamped when the jack heard it, not when it was sent: {median(late) / 1000:.0f} ms of capture plus wire")

    mono = np.frombuffer(b"".join(p for p, _, _ in got), dtype="<i2").astype(np.float64).reshape(-1, CHS)[:, 0]
    seg = mono[:RATE]                                  # a second of the left channel: bins fall 1 Hz apart
    hz = float(np.abs(np.fft.rfft(seg)).argmax())
    check(abs(hz - TONE_HZ) < 25, f"and it is the record: loudest at {hz:.0f} Hz, {TONE_HZ:.0f} was played")
    rms = np.sqrt((mono ** 2).mean()) / 32768
    check(0.1 < rms < 0.35, f"at its level: rms {rms:.2f} full scale")

    src.request_stop()
    check(await until(lambda: "Line In stopped by the server" in log(), 8), "a stop command reaches the line's thread")
    check(await until(lambda: not src.stream_active, 8), "and ends the stream on the server's side")
    check(await until(lambda: "Line In stream ended" in log(), 8), "the Echo says so, and sends nothing more")


async def quiet_line(src, seen, log):
    """the record runs out: a line that stopped feeding reads absent - late on purpose (a gap between two tracks is not
    the end), and this is the report that ends Music Assistant's queue for a line-in"""
    t0 = time.monotonic()
    check(await until(lambda: any(getattr(e, "signal", None) == SignalState.ABSENT for e in seen), 25),
          "when the record runs out, the jack reads absent")
    print(f"     (absent {time.monotonic() - t0:.1f} s after waiting began: a quiet line is reported late)")


async def not_offered(env, state):
    """the owner's switch off (the default): no source role in the hello at all, so no server can ask for the line -
    and beside it an Echo that offers nothing still plays"""
    write_line(os.path.join(state, "line.raw"))
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    env = dict(env, HASSMIC_FAKE_LINE=os.path.join(state, "line.raw") + f":{RATE}:{CHS}",
               HASSMIC_MUSIC=os.path.join(state, "music.raw"), HASSMIC_FAKE_LINE_OUT=os.path.join(state, "line-out.raw"))
    proc, log = echo(state, env)
    server = server_of(asyncio.get_running_loop())
    added = asyncio.Queue()
    server.add_event_listener(lambda _s, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    try:
        client = await connect(server, added)
        check("source@v1" not in (client.info.supported_roles or []), f"no source role in the hello: {sorted(client.info.supported_roles)}")
        check("offering Line In" not in log(), "and nothing said about the jack")
        await server.trust_unpaired(client.client_id)
        await until(lambda: client.role("player@v1") is not None)
        check(client.role("source@v1") is None, f"approved, it plays but never streams: {role_ids(client)}")
        # the room's own copy of the jack does not wait for that leave-out: whether what this Echo is plugged into is heard
        # here is the owner's to decide on the Echo (line_in_monitor), and the two switches never speak to each other
        check(await until(lambda: "line monitor:" in log(), 8), "and still it plays that jack through its own speakers")
    finally:
        proc.kill()
        await server.stop_server()


async def main():
    if "-v" in sys.argv: logging.basicConfig(level=logging.DEBUG)
    async def part(f):
        state = tempfile.mkdtemp()
        env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_SETTINGS=os.path.join(state, "settings"),
                   HASSMIC_OUTPUT_LATENCY_MS="0", HASSMIC_FAKE_ADDRS=os.path.join(state, "addrs"))
        # the Echo's addresses: netaddr.c announces only while it has one besides loopback, which tests/run.py's
        # network namespace does not have
        with open(env["HASSMIC_FAKE_ADDRS"], "w") as a: a.write("127.0.0.1\n")
        try: await f(env, state)
        except Exception:
            print("FAIL " + traceback.format_exc().rstrip().replace("\n", "\n     ")); check.failed = True
            if os.path.exists(os.path.join(state, "log")):
                tail = open(os.path.join(state, "log"), errors="replace").read().splitlines()[-40:]
                print("     the Echo's log, last lines:\n" + "\n".join("       " + l for l in tail))
    await part(streamed)
    await part(not_offered)                      # one server at a time: both use the same fixed ports
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)


asyncio.run(main())



