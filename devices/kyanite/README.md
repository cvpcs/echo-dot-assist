# Echo Link Amp (2019) - `kyanite`

**Runs on a unit.** One Echo Link Amp is installed with it: it comes up into hassmic at boot and was heard end to end over
Home Assistant (2026-12-08) - its identity and entity list, a run started by Home Assistant's wake word, the Line In
streamed back as the request's audio, an announcement fetched and played through its own media path (`idle -> speaking`),
and Identify on its one LED; Music Assistant playing through it was confirmed by ear on the line out. The port was written
from what a rooted Echo Link Amp reported on 2026-12-07 and from its own unpacked firmware (`NS6564`, since 2026-12-08):
the device directory, the Line In capture backend (`src/hassmic/linecap.c`) and what the daemon does with a model that has
no wake word engine are in the tree, they compile for ARM against this firmware, `make unit-linecap` covers the capture
math, `make unit-rotary` its volume knob and `make unit-linemon` playing that input back out (the last of those three has
not been heard through an amplifier yet), CI builds the model. It is cupcake's *shape* (same HAL family, same layout),
not cupcake's builds: every library hash is its own, and
[`docs/re-kyanite.md`](../../docs/re-kyanite.md) says which of that file's findings were checked in this build rather than
carried over.

## What this model is

Fire OS 6.5.6.4 (`NS6564`) on an MT8167, Android 7.1.2 headless, A/B system partitions with the policy at `/sepolicy`,
armv7 userland on a 4.4.22+ arm64 kernel. Amazon's front end runs inside the audio HAL as on the Echo Input (`cupcake`):
the same HAL class layout and the same Line In capture client, in this model's own builds of every library.

Two things make it its own port:

- **no microphones at all**, and no wake word engine either: `/system/lib/libpryon.so`, `libwakewordserver_jni.so` and
  `/system/local/models/` are not in this firmware, and `AFE.cfg` says `"Num Mics" : 0`. There is nothing for Amazon's
  engine to hear even if it were there.
- **a line-level input instead**: the Line In jack on the back panel is the HAL's only real input
  (`AUDIO_DEVICE_IN_LINE`), and stock's own line-in feature records it as Android source **2998** at 48 kHz stereo.

## What hassmic does here

- The assistant hears the **Line In jack**: `board.record_inputs` lists the recorders to try - Fire OS's `linein`
  (2998, 48 kHz, mask 0xc) and, if this HAL will not give that source to us, `MIC` at 16 kHz mono through libasp's "Mic"
  pipeline. `linecap.c` sums the two channels and decimates by `rate / 16000` into the 16 kHz mono blocks the core works
  on, keeps the group that a block boundary cuts in half, reopens the input when it goes quiet or dies (starting again at
  the top of the board's list), and never reports an error to the capture thread where a retry is what is called for. The
  log says which source it got:

  ```
  audio: Line In: recording source 2998, 48000 Hz, 2 channels, mask 0xc
  ```

- **What is on that jack can be heard in this room** (`linemon.c`, "Play Line In through these speakers", on here): what the
  recorder reads goes back out of the Amp's own output at the Music volume, so Home Assistant's replies, its sounds and a
  ringing timer duck it exactly as they duck Music Assistant, the knob turns it down with the music, and a muted Amp is silent.
  Nothing new appears in Home Assistant for it - it rides the music gain, which is what does the ducking. It stands aside while
  "Stream Line In to Music Assistant" is actually carrying that same audio to a server (one record from two places tens of
  milliseconds apart is a flanger rather than stereo) and comes back when the server lets go. Both readers share one recorder -
  Fire OS lets a second recorder start only beside the assistant's own sources
  (`startInput_fosExt_allowMultipleInputStreams`, docs/re-checkers.md) and Line In is none of them, so `linecap.c` keeps a
  position per reader (`LC_SRC`, `LC_MON`) and what a
  slow reader missed is dropped - the monitor never plays capture more than 50 ms old. Checked without hardware by
  `make unit-linemon` and beside Music Assistant's own library in `tests/fake_ma_source.py`; **not yet heard through an
  amplifier**, which is the one thing a wired-up unit still has to say about it.

- **Home Assistant's wake word is this model's default** (`board.no_wake_engine`): with nothing local to hear a word, the
  satellite waits for Home Assistant to start a run and then streams what the jack carries. The page can switch it to a
  microWakeWord model or a wake word plugin once one of them is here; "Amazon's engine" is refused with a word about why,
  and until something listens, the page and Home Assistant's "Wake word engine" problem sensor say what to do.
- Everything else that has an Amazon front end behind it still works as on cupcake: the front end's millisecond clock (so
  `end_of_request`, the wake word's end by the aligner and "as loud as the talker" gating), AEC against what plays, and the
  Sendspin player. Sound detection, the whisper sensor and phone calls over Bluetooth do not exist on this model: no
  microphone to hear them with.
- What it plays goes out of the **line out** (there is no speaker amplifier: `Ext_Speaker_Amp_Switch` off) or the SPDIF
  transmitter, at Android's music-stream volume; one status LED on an AW9120 shows the patterns (`board.ring_leds = 1`);
  the action button is `KEY_HELP` (its `gpio-keys` device has that one key). The **volume knob** works: its pulses come up
  as relative motion from a device Amazon never mapped, so nothing on stock turns the volume with it, and hassmic reads
  them itself (`board.rotary`, `buttons.c`). It is an **endless** encoder - no clicks, no end stops, either way forever - so
  there is nothing absolute to read, only pulses. Measured on a unit: one count per frame in both directions, 6-7 counts to a
  careful half-turn (about 13 to a revolution) and clockwise up (`board.rotary_invert`). It is used as a **Hi-Fi's dial**
  (`board.rotary_points`): one pulse moves the level by one percent and makes no sound at all, and where the turn ended is told
  to Home Assistant, the log and the flash once - a quarter of a second after the hand pauses. So a careful half-turn is 6-7 %
  and the whole range some eight turns of the knob, which is the feel its owner asked for with speakers hanging off this
  output; the smooth part is hassmic's own gain rather than Android's music index, which has only ~31 levels. A model with
  volume **keys** keeps what it always had: decades of ten percent with the beep between them (`HASSMIC_ROTARY=3:1:0` on the Amp
  puts that old reading back without a rebuild - its three fields are `<pulses>[:<inverted>[:<points>]]`). The ring of LEDs
  inside the knob fills with the level as it rises, since `ledcontroller` draws our `volume_step-NN` patterns there, and
  `HASSMIC_KNOB_TRACE=1` logs every frame the knob sends for a unit whose knob feels different; pressing it reports nothing on
  this one, so nothing is asked of it. Which of the Amp's sockets each output control feeds is
  not written down anywhere in the image - `scripts/out-map.sh` finds that out by ear and puts every control back after.

## Unpack the firmware and build

The firmware is Amazon's own update package for this model, the one `install-system.sh` and `scripts/probe.sh` check
against (`FIRMWARE_FILE`, `FIRMWARE_SHA256` in [`device.conf`](device.conf)):

```
update-kindle-kyanite-NS6564_user_5411_0010705249156.bin
SHA-256 9ddbf1278780bc39b07a3497f0ddc8b3352a48b55da2a4e8020bc0420a8284a3
```

Unpack it the way the other A/B models are unpacked, then build (`toolchain/android-ndk-r21e` is what `STUBS=1` needs:
the stub libraries are written as assembly and assembled by the GNU `as` that r21e still ships - a newer NDK's clang has
no `--no-integrated-as` partner and fails on `-EL`, while plain `make DEVICE=kyanite` builds with either):

```sh
FIRMWARE_SHA256=$(sha256sum firmware/kyanite/update-kindle-*.bin | cut -d' ' -f1)   # the value above, before unpacking
unzip firmware/kyanite/update-kindle-*.bin payload.bin -d firmware/kyanite/
python3 tools/payload_dump.py firmware/kyanite/payload.bin firmware/kyanite/images
mkdir -p firmware/kyanite/rootfs
debugfs -R "rdump / firmware/kyanite/rootfs" firmware/kyanite/images/system.img     # ~670 MB: /system, /vendor inside it
curl -fsSL -o toolchain/Magisk-v30.7.apk https://github.com/topjohnwu/Magisk/releases/download/v30.7/Magisk-v30.7.apk   # the installer's magiskpolicy
sha256sum toolchain/Magisk-v30.7.apk   # e0d32d2123532860f97123d927b1bb86c4e08e6fd8a48bfc6b5bee0afae9ebd5
unzip -p toolchain/Magisk-v30.7.apk lib/armeabi-v7a/libmagiskpolicy.so > firmware/kyanite/magiskpolicy32
chmod 755 firmware/kyanite/magiskpolicy32
make DEVICE=kyanite                    # the whole set of binaries into build/kyanite (no kernel module for this model)
tools/mkstubs.sh kyanite               # re-writes stubs/{libopus,libz}.syms from the unpacked libraries and checks that a
                                       # STUBS=1 build then comes out byte-identical to this one
scripts/probe.sh                       # on the rooted unit: must not list any DIFFERENT library
python3 tools/manifest-package.py firmware/kyanite/rootfs/system
                                       # every APK's package name (the manifest's, not the folder's): what
                                       # ALEXA_PACKAGES, SETUP_PACKAGES and STOCK_APPS_OUT in device.conf are written from
```

`debugfs` leaves the image's root as `rootfs/`, with `system/` and `system/vendor/` inside it (`rootfs/system/lib`,
`rootfs/system/vendor/lib/hw`) - which is where `probe.md5`'s paths and `firmware/$DEVICE/rootfs/system` in the Makefile
point. The six hashes of [`probe.md5`](probe.md5) are this package's own files, re-pinned with

```sh
(cd firmware/kyanite/rootfs/system && md5sum $PROBE_FILES) > devices/kyanite/probe.md5
```

and the copies taken off the unit match them. There is no `make kernel-tools DEVICE=kyanite`: Wi-Fi motion has no module
for this model yet ([`docs/re-kyanite.md`](../../docs/re-kyanite.md) names what is missing).

## What is open on hardware still

1. On hardware still: what the HAL does when stock's app takes the Line In while we hold it (the two questions ahead of
   that are answered - an OpenSL ES **player** does open on this model, since an announcement played through the daemon's
   own media path, and the line input came back as a real request's audio; the log says which source `linecap.c` got), and
   which socket each output control feeds: `scripts/out-map.sh --read` first (it changes nothing at all), then its walk
   with something playing through the Amp.
2. Two numbers that must be measured, not copied: the line out's volume curve (`tools/vol-curve.py`; the Dot 2's stands in
   now, `make unit-volcurve` says so) and `board.music_latency_ms` (the latency station; 70 ms stands in). Both are listed
   in PLAN.md.
3. Whether either half of Amazon's ASP control can be disabled at all - `priv-app/EchoAudioService`
   (`com.amazon.device.echoaudioservice`) and `priv-app/AudioControlService` (`com.amazon.device.audiocontrol.ac`), the two
   packages that carry `com.amazon.asp`: `ALEXA_PACKAGES` leaves them alone until someone tries it on a unit, because libasp's
   client talks to their service. The assistant itself, `amazon.speech.sim`, is proved necessary to stop (it holds the Line In
   recorder from boot) and is off the partition on the installed unit - its directory `priv-app/SpeechInteractionManager` is
   gone, no package matching `speech` remains in `pm list packages` - with the satellite recording the line input and playing
   over it all the same; what that costs libasp's front end has not been read off that unit yet
   ([`docs/re-kyanite.md`](../../docs/re-kyanite.md) has the table).
4. R0rt1z2's unlock thread for this model. `device.conf` says `INSTALL=twrp-ab` because that is what its partition layout
   is - A/B system-as-root with the policy at the root of `system`, like cupcake's - and [`setup.sh`](setup.sh) walks that
   layout: unlock and boot TWRP by hand as the thread says, Amazon's package into both slots (which wipes what the Echo
   collected), donut's boot-root, then build, lock down, join Wi-Fi and install; an Amp rooted already skips those three
   steps. What the file cannot name yet is the thread - not written as of 2026-12-11 - so its `XDA` line is empty and the
   unlock step says that in words instead of printing a link that goes nowhere; fill it in when the thread is up, with
   what the tool is called there (`setup.sh` guesses `kamakiri-kyanite`, donut's and cupcake's pattern). Nothing of an
   unlock is run, wrapped or retold by this repository either way.

Those are the commands from the unlock onward: stock firmware into both slots and donut's boot-root, done by hand as
R0rt1z2's thread says (item 4 above), leaving a Fire OS with verity off, root adb open and `ro.build.type=userdebug`.
`scripts/setup.sh kyanite` walks all of it - unlock into TWRP, Amazon's package into both slots (which wipes what the Echo
collected), boot-root, then these steps - and stops wherever one needs a hand; an Amp rooted already says so at the start
and skips to item 2. Cupcake's sequence, without the Wi-Fi module and with Android's own Wi-Fi switch (`wifictl.dex`,
since `ANDROID=1`):

```sh
scripts/deploy.sh                    # binaries to /data/local/hassmic; adb shell sh /data/local/hassmic/run.sh
adb shell sh /data/local/hassmic/lockdown.sh                 # firewall: local addresses only
mkdir -p secrets && printf '%s\n%s\n' 'My SSID' 'my passphrase' > secrets/wifi.conf
scripts/wifi-join.sh                 # through Android's WifiService
scripts/install-system.sh            # names itself "Echo Link Amp a4002b" (its model and MAC: the unit read on 2026-12-07)
```

Later updates go over Wi-Fi with `DEVICE=kyanite scripts/ota-push.sh <echo-ip>` - `DEVICE` because a push cannot ask an
Echo it reaches over the network what model it is. Its answer line is worth reading on the Amp rather than in the script:
a bundle that root installs restarts hassmic before the Echo sends a verdict, so the push prints `FAILED no answer` even
while `boot.log` says `update: ... installed (signed with update.pub), restarting`.

Also open, and worth having: something for the volume knob's press to do (it reports nothing on this unit, so there is
nothing to hang an action on yet), Ethernet (`eth0` is real hardware here, and a rackmounted
Amp may have no Wi-Fi at all - the Wi-Fi switch speaks wlan0 only), and the SPDIF jack, which is another input of the same
shape if its source can be found.
