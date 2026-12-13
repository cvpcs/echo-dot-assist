# Echo Link Amp 2019 (kyanite), Fire OS 6.5.6.4 (NS6564/5411): armv7 (armeabi-v7a only, in an armv8l user space on a
# 4.4.22+ arm64 kernel), Android 7.1.2 bionic (API 25 on the device, API 24 NDK target as the other models).  cupcake's
# shape - MT81xx with Amazon's front end inside the audio HAL and the Android framework running headless - on the MT8167
# instead of the MT8516, and with no microphones at all: the HAL's only input besides the remote submix is its Line In
# jack (AUDIO_DEVICE_IN_LINE), so that is what the assistant hears (board.record_inputs, linecap.c; docs/re-kyanite.md).
TARGET  := armv7a-linux-androideabi24
# Backends (src/hassmic/audio.h, wake.h) and the stock libraries they link against, from $(STOCK).  No Amazon mixer
# daemon here either: audio goes through Android's AudioTrack/AudioRecord (audio_android.c; the Line In layer of it,
# linecap.c, comes in with it by the Makefile's rule).
AUDIO   := src/hassmic/audio_android.c
# Nothing to hear a wake word with: /system/lib/libpryon.so is not in this firmware, nor libwakewordserver_jni.so, nor
# /system/local/models at all - and there is no microphone for one to listen to (wake.h's vendor engine stands aside;
# board.no_wake_engine has Home Assistant's wake word as this model's default, main.c).  Sound detection and whisper
# follow the engine (sound_none.c, whisper_none.c).
WAKE    := src/hassmic/wake_none.c
# The stock libraries the build links against: this firmware's own builds of libopus and libz (NS6564; not cupcake's,
# which is NS6575).  No libpryon.so here at all, so nothing to link for the wake word.
LIBS    := libopus.so libz.so
# NDK system libraries the backend needs (not stock: no stubs for them)
SYSLIBS := -lOpenSLES

# One LED (AW9120 at i2c 2-002d) behind Amazon's ledcontroller and the Dots' led-resources: ring.c with board.ring_leds 1.
# Its build of ledcontroller and libled_hal.so differ from cupcake's, so both are in probe.md5.

# Wi-Fi motion: not built for this model yet.  The driver is the gen4m wlan_mt76x8_sdio.ko on a 4.4.22+ arm64 kernel
# (donut's and cupcake's family, so src/kmod/hassmic_rcpi4m.c is the file to start from), but kyanite's own kernel config
# was not taken off the unit, and a module built on another model's vermagic will not load.  PLAN.md carries the entry.
