# Echo Link Amp (`kyanite`): no microphones, and a Line In that works

Read off a rooted Echo Link Amp over adb on 2026-12-07, then unpacked from its own update package
(`update-kindle-kyanite-NS6564_user_5411_0010705249156.bin`, SHA-256 pinned in `devices/kyanite/device.conf`) on
2026-12-08: the six files of `probe.md5` pulled off the unit are byte-identical to the ones in that package's
`system.img`, so what is written here holds for the firmware an install writes, not only for one unit. What is still open
is named at the end.

## Identity

| | |
|---|---|
| `ro.product.device` | `kyanite` (no `_puffin` suffix, as on cupcake) |
| `ro.product.model` | `AEOKY` |
| `ro.build.display.id` | `NS6564` - Fire OS 6.5.6.4, incremental `0010705249156`, serial 5411 |
| fingerprint | `Amazon/kyanite/kyanite:6.0/NS6564/5411N:user/amz-p,release-keys` |
| Android | 7.1.2, API 25, `armeabi-v7a` only (`abilist64` empty), `ro.build.characteristics=headless` |
| SoC | MT8167 (`ro.board.platform`, `ro.hardware`; device tree model "MT8167B") - **not** cupcake's MT8516 |
| kernel | 4.4.22+ SMP preempt, `armv8l` user space, modversion string `aarch64` |
| A/B | yes: `ro.build.ab_update=true`, `system_root_image=true`, `ro.boot.slot_suffix=_a`, policy at `/sepolicy` |
| what this unit had | `uid=0(root)` in `u:r:su:s0`, Enforcing, `ro.boot.veritymode=disabled`, `buildvariant=userdebug` on the command line: donut's boot-root did its work |

So kyanite is cupcake's shape - MT81xx, Android 7.1.2 headless framework, Amazon's front end inside the audio HAL - on the
Tablet 7/Moana SoC. What makes it a port of its own: it has no microphones at all.

## No wake word engine, and nothing to run instead

- `/system/lib/libpryon.so` is **absent**, and so are `libwakewordserver_jni.so` and `/system/local/models/` entirely
  (`/system/local` holds only `share/`). No AED, no NTT, no PMA model folders - nothing for `wake_pryon.c` to load.
- `/vendor/etc/audio-algorithms/AFE.cfg`: `"Num Mics" : 0`, `"Mics SamplingRate" : 16000`.
- `/proc/idme` still carries the calibration sites of a four-microphone device (`miccal.0`…`miccal.6`); all of them empty
  here, which is how Amazon's own build knows not to open a recorder (its line-in feature records the jack instead).
- The Amp still runs its (silent) assistant stack: `amazon.speech.sim`, `EchoAudioService`, `AudioControlService`.
  `amazon.speech.sim` is the one that matters for a port: it holds the Line In recorder from boot (below), so it has to be
  disabled before hassmic can record anything.

With no engine in the firmware, `devices/kyanite/device.mk` links `wake_none.c`, and with it `sound_none.c` and
`whisper_none.c` (the Makefile turns both off with the engine). `board.no_wake_engine = 1` is what tells the core: Home
Assistant's wake word becomes this model's default, "Amazon's engine" is refused on the page, and the satellite says so on
every page and in Home Assistant's "Wake word engine" problem sensor until a microWakeWord model or a wake word plugin is
here (main.c). Sound detection and the whisper sensor do not exist on this model.

## Audio: one codec in, one out, plus a coaxial/optical input

ALSA card 0 `mt-snd-card` (`/proc/asound/pcm`):

```
00-00 HMDI_PLayback       p    00-05 BTCVSD_Playback      p+c   00-08 MultiMedia2_PLayback p
00-01 TDM_Capture         c    00-06 DL1_Playback         p     00-09 VOIP_Call_BT_Capture c
00-02 MultiMedia1_Capture c    00-07 DL1_AWB_Record       c
00-03 AWB_Record          c    00-04 BTCVSD_Capture       p+c
```

- `/system/etc/audio_policy_configuration.xml`: primary HAL 3.0, one output mixport (`primary output`, PCM_8_24 at
  48 kHz stereo) routable to Speaker / Wired Headset / Wired Headphones; one input mixport (`primary input`, PCM_16 at
  8000-48000 Hz, mono and stereo) fed by `Wired Headset Mic` and **`Line In`** - and that devicePort itself declares
  only `AUDIO_FORMAT_PCM_16_BIT` at **48000 Hz**, masks `AUDIO_CHANNEL_IN_MONO,AUDIO_CHANNEL_IN_STEREO` (so 48 kHz is the
  rate to ask for; the wider range in the dumps above is the mixport's, not the jack's).
  `attachedDevices`: `Speaker`, `Line In`; `defaultOutputDevice`: Speaker.
- The codecs on I2C (`/sys/bus/i2c/devices/*/name`): `2-004c cs42526` (stereo ADC + DAC: the line in *and* the line out),
  `2-0011 cs8406` (SPDIF receiver: the coaxial/optical jack), `2-0010 cs8422` (SPDIF transmitter, to a TV),
  `1-0057 rt5738_l`, `2-002d aw9120_led`. The mixer agrees: `CS42526 ADC Gain 23 23`, `AIN Mux = EXT ADC`,
  `SPDIF In En 0`, `CS8406 Mute Switch On`, and per-channel `CS42526 Volume Control AOUT1/AOUT2/AOUT3`.
- There is no speaker amplifier on a board with no speaker: `Ext_Speaker_Amp_Switch` is off, and what it plays goes out of
  the line out or the SPDIF transmitter. Android's music stream carries that (max index 30 in `dumpsys audio`, so
  `board.volume_steps = 30`).

### Line In works, and stock records it as source 2998 (`linein`)

While the unit idled, `dumpsys media.audio_flinger` showed, up since boot:

```
Input thread AudioIn_1E: 48000 Hz, pcm16, 2 ch (left, right), HAL frame count 768
  Input device: 0x80008000 (LINE)   Audio source: 2998 (linein)
  1 track active: client ... (amazon.speech.sim), 48000 Hz, fCount 2304
```

and `dumpsys media.audio_policy`'s input dump the same session (`ID: 5`, 48000, format 1, channels 0xc, devices
0x80008000, "input source: 2998"). The kernel agreed: `pcm2c` (`MultiMedia1_Capture`) RUNNING, owner_pid that thread's
TID, S16_LE stereo 48000, period 768 / buffer 3072. `tinycap` on `pcm1c` while it runs cannot start: the capture path is
exclusive (the tiny* tools just block), which is also why our recorder and Amazon's app cannot share the input - see
`ALEXA_PACKAGES` in `devices/kyanite/device.conf`.

That maps to cupcake's HAL reading exactly (`getAspPipelineType`): 6/1999 -> ASR, 7 -> Voice, 1 (MIC) -> 2, 2999 ->
SwwRef. A source outside that table bypasses libasp - which is what a line-level input wants: no AGC, no canceller, no
resampler. The symbols in `/vendor/lib/hw/audio.primary.mt8167.so` name the whole path
(`AudioALSACaptureDataClientLineIn::readPCMByPass`, `copyCaptureDataToClient`).

So `board.record_inputs` (devices/kyanite/board.c) tries 2998 at 48 kHz stereo mask 0xc first, as proven above, and MIC at
16 kHz mono second: the fallback for a HAL that gives a line-level source only to its own apps. `linecap.c` mixes either
to the 16 kHz mono block the core works on and says in the log which one it got (tests/unit/linecap_test.c holds the
mix-down, the tries and what happens when an input goes quiet or starts refusing).

### Outputs: which control reaches which socket

Android only knows three output sinks on this model - Speaker, Wired Headphones, Wired Headset - and its policy feeds all
of them from one "primary output" mixPort (`system/etc/audio_policy_configuration.xml`), so the choice of jack is made
inside Amazon's HAL out of ALSA controls whose names say nothing a person would recognise. What the card answers on a unit
idling with Music Assistant playing through the line out (`tinymix -D 0`, card 0; numid, kind, name, value):

| numid | control | value seen | what it plausibly feeds |
|---|---|---|---|
| 23 | `CS42526 Volume Control AOUT1` | `255 255` | one of the CS42526's three analogue outputs - line out, or the headphones |
| 24 | `CS42526 Volume Control AOUT2` | `0 0` | another of them, held shut by the HAL right now: the one this unit is not using |
| 25 | `CS42526 Volume Control AOUT3` | `255 255` | the third |
| 37 | `Ext_Speaker_Amp_Switch` | Off | on to the board's passive output stage - the speaker terminals, presumably |
| 16, 17 | `CS8422 SDOUT1 Mute`, `CS8422 SDOUT2 Mute` | Off | the CS8422's two SPDIF transmitter legs: which is coaxial and which optical (or whether one is unused) is open |
| 8, 9 | `SPDIF In`, `SPDIF In En` | all `0`, `0` | the CS8406 *receiver*: those are the Amp's coaxial/optical inputs, not its outputs |

Amazon's own `/vendor/etc/mixer_paths.xml` speaks of `LINEOUT Mux` and `HPOUT Mux`, which this kernel does not expose at
all; what it exposes instead is a codec matrix of sixty-odd BOOL switches named for what they connect (`O09 I03 Switch`,
`I2S O03_O04 Switch`, `MRG BT O02 Switch`, with `AIN Mux` = EXT ADC and `DAIBT Mux` = MRG), which is the route the HAL
walks to reach an AOUT. Two of its controls are not settings at all - `DL1 Timestamp` (10) and `HDMI Timestamp` (11) answer
a hex number that changes on every read - which is why a tool that promises to restore the card must check only what it
touched, as `out-map.sh` does. Nothing in the image says which AOUT is which socket. One thing the unit shows by itself,
though: playing Music Assistant through it put audio on the **line out** RCA jacks, and plugging headphones into that same
jack silenced the line out and moved the audio to the headphones with nothing asking for it (heard on a unit, 2026-12-08).
The analogue output therefore already follows the jack on its own - `ACCDET` reports the insertion and the HAL moves the
stream - so the first question is not how to route outputs but whether we ever need to. `scripts/out-map.sh` exists for
that day: it walks the candidate controls, asks what you heard, and puts every one back; until then it stays unused.
**`scripts/out-map.sh`** does that with a person at the speakers: it moves one control at a time, asks which socket went
quiet or came to life, and puts everything back where it started (its own journal, replayed on `finish` *and* on Ctrl-C;
a BOOL is moved by `0`/`1` because this tinyalsa refuses strings for anything but ENUMs, an INT keeps both of its numbers).
`--list` prints the card and `--read` changes nothing at all - it takes the card's state, Android's route (`dumpsys audio`)
and 25 s of jack events while the headphone plug is moved, which is how the ACCDET device's meaning gets read without any
risk to a pair of speakers. The answers go into `device-logs/out-map-<time>/results.md`.

## The front end's clock runs anyway

- `audioserver_service` (`com.amazon.asp.IAudioSignalProcessor`) is up, `libaspclient.so` is its client, and the HAL and
  AudioFlinger link libasp. `/system/lib/hw/audio.primary.default.so` (18 KB) is AOSP's stub and is *not* the HAL in use -
  `audio.primary.mt8167.so` from /vendor/lib is - so a recorder here can only be had as Android's AudioRecord
  (`audio_android.c`'s `nat_open_on`, libmedia by dlsym), which is also what no OpenSL ES preset can name the parameters of.
- The front end writes its one-bit-per-128-samples record into the lowest bit of the stream (docs/re-vad.md) whatever the
  source; at 48 kHz that is once per 2.67 ms, ~3.5 bits per 768-frame period.
- `afe_arbitration(ts, te, json)` asked around a position 319 ms ahead of what was handed out answered with real numbers
  (`[10338, [...], 4, 0, ...]`, `as_json_len 955`, err none) - so that clock counts **milliseconds**, exactly as afemeta.c's
  `clock_us()/1000` has it. micend, the wake word's end and "as loud as the talker" are therefore usable here as they are.
- The beam direction for the ring (liblipc `com.amazon.ledd`) is not: no liblipc, no mixer - as on cupcake already, so the
  listening ring simply does not turn towards whoever is speaking.

## Buttons, LED, sensors, Bluetooth, Ethernet

- Input devices (`getevent -il`, and `getevent -p /dev/input/eventN` for what each can report - this kernel has no
  `/sys/class/input/event*/device/capabilities` file): `gpio-keys` (event5) with **one key, code 0x8a** = KEY_HELP, which
  `gpio-keys.kl` calls BUTTON_MODE (device tree `/proc/device-tree/gpio-keys/button@0/linux,code`; no mute key, because
  there is no microphone to mute); **`volumectrl@0`** (event3), the kernel's rotary-encoder for the volume knob, reporting
  `REL_X`, `REL_Y` and key code `0x110` (BTN_LEFT, i.e. the knob can be pressed); inert `COAXIAL_INPUT`, `OPTICAL_INPUT`
  and `ACCDET` devices from the codec drivers; `hwmdata`; and an `amazon_touch` uinput (`ABS_MT_*` plus key `0x14a`) with
  no screen behind it. `/system/usr/keylayout` has nothing naming `volumectrl@0` - only `gpio-keys.kl`, `ACCDET.kl`,
  `AVRCP.kl` and a `Vendor_1949_Product_0405.kl` for an accessory - so Android's InputReader opens the encoder, maps no
  code of it, and on stock **turning the knob changes nothing at all**. hassmic reads it itself (see below); `board.keypad`
  stays gpio-keys, whose one key is KEY_HELP and therefore already the action button here.

- No `/sys/devices/platform/gpio-privacy/state` on this model (`/init.project.rc` chowns a file that is not there), so
  `board.privacy_state = NULL`.

### Volume knob (`volumectrl@0`, event3)

What the tree says, and what a hand on a unit answered on 2026-12-08 (`HASSMIC_KNOB_TRACE`, 107 counts over sixteen turns):

| | |
|---|---|
| driver | `rotary-encoder`, node `volumectrl@0`; its `linux,axis` says `volumectrl`, which mainline maps to no axis, so both `REL_X` and `REL_Y` are declared (0x0000, 0x0001) |
| press | key code `0x110` (BTN_LEFT / BTN_MOUSE), and the device tree says `linux,button`, so it is meant to be pushable - but **pressing it sends nothing**: with the trace armed, held presses and quick taps recorded no `EV_KEY` at all on event3, so either this unit's switch is not wired or its line is polled by something else. `buttons.c` logs such a key if one ever arrives and acts on nothing |
| turning | **endless**: no clicks, no end stops, either direction for as long as your hand goes. There is no position to read, only deltas, which `buttons.c` accumulates so that every whole handful becomes one of the steps the volume keys make. Measured: the driver hands over **one count per frame** in both directions - a careful half-turn carries **6-7 counts** (about 13 to a revolution) at 7-9 a second, a fast spin **35-40** a second and still one count a frame. First read as three counts to one of the keys' 10 % steps (`board.rotary_per_step = 3`): two steps to a careful half-turn and some five turns across the range - at one count a step the first quick spin jumped the volume 80 %, which is what the two-steps-a-frame cap below is for. Since 2026-12-11 the same counts drive **points** rather than jumps: `board.rotary_points` with `rotary_per_step = 1`, so one count is one percent and makes no sound, and where the turn ended is reported once the hand pauses (main.c's `on_volume`, `volume_told()` after `VOL_KNOB_SETTLE_MS` = 250 ms) - 6-7 % to a careful half-turn and some eight turns across the range, which is what an endless knob with ~13 counts to a revolution is for when speakers hang off this output. The fine part cannot come from Android, whose music index has ~31 levels; it comes from hassmic's own gain, which `audio_android.c` glides from value to value (resample.c's `gain_glide`) |
| rollover | the tree sets `linux,rollover`, so when the driver's own position counter runs out it reports one large delta rather than nothing; `buttons.c` holds a frame to two steps for that reason - with an endless knob a fast spin must not slam the volume either. Not seen: four revolutions one way and back in one session never batched two counts into a frame |
| which axis, which sign | **`REL_X`** (`REL_Y` never moved in any turn), and clockwise is **negative** `REL_X`, so `board.rotary_invert = 1`. The knob's own ring is what gave the sign away: `ledcontroller` renders the `volume_step-NN` patterns there, which is what `volume_led()` asks for on every change, and un-inverted that ring emptied as the hand turned up |

Read such a thing off hassmic's own log rather than `getevent`: on this model a background `getevent` dies when the adb session that
started it closes, while `HASSMIC_KNOB_TRACE=1` makes the daemon write every frame the driver hands it - each delta and each
key with a millisecond stamp - into `/data/local/hassmic/boot.log`. Turn it ten times one way and ten the other, once slowly
and once fast, press it, then count the pulses a comfortable turn carries, note the sign of clockwise and what a press
sends; that is how the rows above were filled in. `make unit-rotary` covers what the reader does with those answers, and its
third run replays this unit's trace at its board's numbers.

- Light: one LED on an **AW9120** at i2c `2-002d`, behind Amazon's `ledcontroller` binder and the Dots'
  `/system/etc/led-resources` (`aw9120.ledcalibparams=1,0x7f5ae0,0xffffff` on the boot line, `/proc/idme/ledparams`) - so
  `board.ring_leds = 1`, as on cupcake's LP5562.
- No light sensor, and no `IIO` device under any i2c port. Thermal zones: `skin_virtual`, `case_virtual`, `wifi_temp` -
  **no `mtktscpu`**, so `board.thermal_type` is `skin_virtual`: the skin of a box on a shelf is what means something.
- Bluetooth: `/dev/stpbt` (`bluetooth net_bt_stack` 0660), `btmtksdio.ko`, MT7668 combo chip
  (`wifi_mt7668_sdio` node with `wlan_mt76x8_sdio.ko`), address in `/proc/idme/bt_mac_addr` (`btmac.sh`). Android's own
  stack owns it in stock, as on cupcake; hassmic takes it raw.
- **Ethernet**: a real STAR-MAC NIC on `eth0` (MAC in `/proc/idme/eth_mac_addr`, DOWN here),
  `persist.ethernet.support=1`, `com.amazon.device.ethernetcontroller` running and
  `/system/etc/permissions/android.hardware.ethernet.xml` present. Not part of this port - the Wi-Fi switch speaks wlan0 -
  but it is why an Amp in a rack may have no Wi-Fi at all, which an install has to notice.

## Its own builds of the same libraries

Read this before carrying anything from `docs/re-cupcake.md` over: the Echo Input runs NS6575, the Amp NS6564, and every
one of these files is a different build - none of cupcake's hashes matches (the four audio libraries were first written
down here as cupcake's byte for byte, which the unpacked package showed wrong):

```
                                       kyanite NS6564 (probe.md5)          cupcake NS6575 (its probe.md5)
lib/libasp.so                          9fb5131317cb91745d50675a25546771    d482f825dc8e5c59b0a997e45afd0577
lib/libaspclient.so                    164eb46f99d9f2dec914644bc997993e    ffe6b367592a773c573eba5f90fab1a9
lib/libaudioflinger.so                 f4232ff2a830dd3399982efdf77b17ce    3962508749d27562e9f5d8f534503f35
vendor/lib/hw/audio.primary.mt8167.so  7e18117f996a1a7930f4d77c6dcbc645    31ffe322a111458baeadee4d0dfec2f8
lib/libled_hal.so                      21801acb439d8ec1f7b00c1688f89c87    cc95e5fa8e34b996b3b0bcec8236c103
bin/ledcontroller                      331b43efadd2436cc25562db3c683175    fbce32ba9ec286e1c2e19cd0585ec642
```

What does carry over is the shape, and each of those points was checked in *this* build rather than assumed: the same HAL
file name for the same SoC family, its `AudioALSACaptureDataClientLineIn` capture client present (68 strings naming it,
`readPCMByPass` among them), `getAspPipelineType` there too (the source -> pipeline map that puts a record source outside
Amazon's table on a plain copy-through path), libasp's binder service `com.amazon.asp.IAudioSignalProcessor` in the
framework's service list, and `AFE.cfg` with `"Num Mics" : 0`. What is *not* to be trusted across the two builds: offsets,
symbol addresses, and anything measured on cupcake - including a volume curve and an output latency (both still unnamed
here; PLAN.md).

Built against this firmware on 2026-12-08: `make DEVICE=kyanite` compiles and links without a warning in the model's own
files, and `tools/mkstubs.sh kyanite` wrote `devices/kyanite/stubs/{libopus,libz}.syms` (this firmware's own lists - six
and fourteen names, fewer than cupcake's since no libpryon is here) and rebuilt the binary from them identical. CI builds
the model with `STUBS=1` now too (`kyanite` is in `.github/workflows/build.yml`).

## The Amazon apps in this image

Every package name below is the `package` attribute of that APK's manifest, read out of this image with
`tools/manifest-package.py`:

    python3 tools/manifest-package.py firmware/kyanite/rootfs/system     # "<app|priv-app>/<Dir> <package>" for every APK

which matters on this image because directory and package disagree in both directions:

| directory (`/system/priv-app`) | package | what it is here |
|---|---|---|
| `SpeechInteractionManager` | **`amazon.speech.sim`** | the assistant client that holds the Line In recorder from boot, so the app hassmic has to stop. A search for a file named `*speech.sim*` turns up only its `/system/etc/default-permissions/permissions_amazon.speech.sim.xml` and its `SimJobSchedulerAPI.xml`, which is how an earlier pass of this document read the assistant as absent from the image and expected it to arrive later as a module: it is here, under another directory's name |
| `EchoAudioService` | `com.amazon.device.echoaudioservice` | one half of Amazon's ASP control. Both halves declare `com.amazon.asp`, which a string-level look at these manifests mistakes for their package |
| `AudioControlService` | `com.amazon.device.audiocontrol.ac` | the other half; together these are where libasp inside the HAL has its service |
| `AmaSetupService` | `com.amazon.amasetup.service` | setup mode (`SETUP_PACKAGES`) |
| `com.amazon.echo.csm.oobe` | `com.amazon.echo.csm.oobe` | setup mode's account/registration step (`SETUP_PACKAGES`) |
| `com.amazon.whisperjoin.middleware` | `com.amazon.whisperjoin.middleware` | the frustration-free-setup credential middleware; cupcake's build carries the same app as `.v2`, this older one has no suffix (`SETUP_PACKAGES`) |
| `CSMBluetoothV2` | `com.amazon.device.csmbluetooth.service` | Amazon's Bluetooth service, used by setup mode and by pairing |
| `CSMBluetoothV2KBluetoothController` | **`com.android.settings`** | Android's Settings, under a directory name that says otherwise: taking it off the partition takes Settings with it, and crown's install is what Settings without its Amazon apps looks like (`docs/re-crown.md`) |
| `FireOSDownloadProvider` | **`com.android.providers.downloads`** | Android's own download provider - the one crown found `com.android.providers.downloads` loads its library from, and the route the updater takes Amazon's modules in through |
| `DeviceSoftwareOTA` | `com.amazon.device.software.ota` | the updater app (`UPDATE_PACKAGES`) |

So `ALEXA_PACKAGES` in `device.conf` names only `amazon.speech.sim` - proved necessary (it is the recorder's owner) and, now
that its APK is found, also reachable: `STOCK_APPS_OUT` takes it off the partition with the rest of cupcake's list narrowed
to what this image ships, because pm disable does not hold Amazon's persistent apps (checkers wrote that down, cupcake acts
on it) and here that app is exactly the one that must not come back. `com.amazon.asp`'s two services are deliberately
**not** disabled before anyone has tried it: with libasp inside the HAL, its service is what that library's client may be
talking to (`docs/re-cupcake.md` argues the same for the Echo Input), and silencing it could take the front end's clock -
and with it `end_of_request`, the wake word's end and the talker gating - down with it. An install on hardware tries it as
a separate step.

## What is open before this port runs

1. Installed on a unit (2026-12-08): an announcement played through an OpenSL ES player of its own, and the line input came
   back as a real request's audio - so 2 and 3 below are answered, each in its log; what that unit has not been asked is
   what the HAL does when stock's app takes the input while we hold it.  What is still open is how a *new* Amp gets here:
   the route is cupcake's on donut's chip - TWRP and Amazon's package into both slots, then donut's boot-root
   (`INSTALL=twrp-ab` matches its layout: A/B system-as-root, policy at the root of `system`) - but R0rt1z2 has not written
   his thread for this model yet, so `devices/kyanite/setup.sh` names no link (its `XDA` line waits empty) and runs no
   unlock of its own; put his address in that line when it is up.
2. Whether an OpenSL ES **player** opens on this model: capture does not need one (the native AudioRecord path), but
   playback in `audio_android.c` is OpenSL ES. If a player refuses, playback moves onto libmedia's AudioTrack beside the
   recorder that already works there.
3. Which record source Line In answers for *us* - 2998 or, failing that, MIC - and what the HAL does when another app
   takes the input while we hold it (`linecap.c` reopens through the board's list and says which it has).
4. The volume curve of its line out (`tools/vol-curve.py`, PLAN.md) and `board.music_latency_ms` (the latency station;
   70 ms stands in until someone measures).
5. Whether either half of `com.amazon.asp` can be disabled at all - the table above says why `ALEXA_PACKAGES` leaves them
   alone for now - and, once something is installed, whether taking `amazon.speech.sim` off the partition with the rest of
   `STOCK_APPS_OUT` leaves libasp's client path standing: the app that owns the recorder goes, the service libasp registers
   with stays.
6. The Wi-Fi motion module: the driver is the gen4m `wlan_mt76x8_sdio.ko` on a 4.4.22+ arm64 kernel (donut's and
   cupcake's family, so `src/kmod/hassmic_rcpi4m.c` is the file to start from), but this model's kernel config was never
   taken off the unit, and a module built on another model's vermagic will not load. `device.conf` leaves `KMOD` empty,
   so nothing is loaded and the page has no such switch here.
