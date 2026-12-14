/* Echo Link Amp 2019 (kyanite), Fire OS 6.5.6.4 (NS6564/5411).  Device facts read off a rooted Echo Link Amp on
 * 2026-12-07 (docs/re-kyanite.md); nothing here is taken from another model's firmware unless the line says so. */
#include "board.h"
#include <stddef.h>

const struct board board = {
    .model = "Echo Link Amp (kyanite)",
    .project = "hassmic.echo-link-amp",
    .product = "Echo Link Amp (hassmic)",
    .default_name = "Echo Link Amp",                                  /* + MAC: "Echo Link Amp 5695c4" */
    .codename = "kyanite",

    /* gpio-keys holds the action button only: key 0x8a = KEY_HELP and nothing else (device tree
       /proc/device-tree/gpio-keys/button@0/linux,code = 0x8a; getevent -p /dev/input/event5 on the unit lists that one
       key, which is what gpio-keys.kl calls BUTTON_MODE).  The Amp has no mute switch - there is no microphone to mute.
       Its volume control is a rotary encoder: getevent -p /dev/input/event3 ("volumectrl@0") reports REL_X, REL_Y and
       BTN_LEFT for its press, and nothing in /system/usr/keylayout names that device (Amazon's InputReader opens it and
       maps no codes), so on stock the knob changes nothing at all.  buttons.c takes its pulses for it.  It is an endless
       encoder - no clicks, no end stops - so only deltas mean anything; how many pulses a comfortable turn carries and which
       way clockwise turns were measured on a unit 2026-12-08 (docs/re-kyanite.md "Volume knob", HASSMIC_KNOB_TRACE=1 writes
       every frame to the log). */
    .keypad = "name:gpio-keys",                                       /* by name, as gpio-keys.kl has it; the Amp's event5 */
    .grab_keys = 1,                                                   /* Android's framework runs and would act on keys too */
    .rotary = "name:volumectrl@0",                                    /* the kernel's rotary-encoder for the front knob */
    .rotary_per_step = 1,                                             /* one pulse makes one percentage point now (rotary_points below), so the
                                                                       driver's one count per frame is one point; a runaway driver or the
                                                                       rollover its tree sets is still held to two steps a frame (buttons.c) */
    .rotary_points = 1,                                               /* the feel of a Hi-Fi dial instead of ten percent with a tone between every
                                                                       step (main.c on_volume): measured on this unit, one count per frame both
                                                                       ways, 6-7 counts to a careful half-turn and 35-40 a second to a fast spin,
                                                                       so a careful half-turn is now 6-7 % and the whole range some eight turns of
                                                                       the knob */
    .rotary_invert = 1,                                               /* clockwise came as negative REL_X and turned the volume down, so
                                                                        the rotor ring (ledcontroller's volume_step-NN, which follows the
                                                                        level) emptied as the hand turned up: inverted, clockwise fills it */
    .privacy_state = NULL, .privacy_input = NULL,                     /* no gpio-privacy driver on this model (its
                                                                       * /init.project.rc chowns a state file that is not there) */

    .bt_dev = "/dev/stpbt",                                           /* MT7668 over BTMTKSDIO (btmtksdio.ko), as cupcake's */
    .bt_service = NULL,                                               /* Android's stack (com.android.bluetooth) goes off with the rest */
    .bt_mac = "/proc/idme/bt_mac_addr",                               /* 12 hex digits, as btmac.sh reads it */

    /* No wake word engine and no microphones: /system/lib/libpryon.so, libwakewordserver_jni.so and
       /system/local/models are not in this firmware, and /vendor/etc/audio-algorithms/AFE.cfg says "Num Mics" : 0.
       Home Assistant's wake word is therefore this model's default (main.c), until the owner adds a microWakeWord model
       or a wake word plugin; wake_id and wake_manifest stay unset because there is nothing to load. */
    .no_wake_engine = 1,
    /* What the assistant hears: the Line In jack on the back panel, which is this HAL's only real input
       (audio_policy_configuration.xml lists Speaker + Line In as attached devices).  Both tries record it the way
       stock's own line-in feature does - dumpsys media.audio_flinger on a unit idling showed, since boot:
       "Input device: 0x80008000 (LINE), Audio source: 2998 (linein)", 48 kHz, 2 channels, format pcm16, and the kernel
       agreed with pcm2c (MultiMedia1_Capture) RUNNING at S16_LE stereo 48000 - and linecap.c mixes that down to the
       16 kHz mono block the core wants.
       2998 is Amazon's own source, outside MTK's ASP table, so the HAL copies the codec straight through
       (AudioALSACaptureDataClientLineIn::readPCMByPass): no AGC, no canceller, no resampler.  0xc is the mask the HAL
       declares that input with (AUDIO_CHANNEL_IN_STEREO, its dump's "channel masks:0x000c, 0x0010").  The second try is
       MIC, which this HAL routes through libasp's "Mic" pipeline (getAspPipelineType: 1 -> 2) - asked at 16 kHz mono,
       what that pipeline hands out (cupcake records its microphones exactly so) - for the case where the HAL gives a
       line-level source only to its own apps.  Whether it routes Line In at all there is an open question: linecap.c
       says in the log which of the two it got. */
    .record_inputs = { { 2998, 48000, 0xc, 2 }, { 1, 16000, 0x10, 1 }, { 0, 0, 0, 0 } },
    /* and that first one is a jack a person plugs an amplifier or a turntable into, so this Echo can hand the whole
       signal to Music Assistant for the rest of the house (linesrc.h): 48 kHz stereo straight off the CS42526 ADC, past
       Amazon's AGC and canceller (source 2998 is outside MTK's ASP table - readPCMByPass), which is what music needs. */
    .line_source = 1,

    .earcon_dir = "/system/local/share/earcon/base/",                 /* /system/local holds only share/ here; the folder
                                                                       * itself was not listed on the unit read - sounds.c
                                                                       * takes the blip where a file is missing */
    .thermal_type = "skin_virtual",                                   /* the zones here are skin_virtual, case_virtual and
                                                                       * wifi_temp: no mktscpu, and the skin of a box on a
                                                                       * shelf is the one that means something */
    .volume_steps = 30,                                               /* dumpsys audio: Android's music stream tops out at index 30 */
    .ring_leds = 1,                                                   /* one LED on the AW9120 at i2c 2-002d (ledcontroller's
                                                                       * own build; aw9120.ledcalibparams on the boot line) */
    .light_sensor = { NULL },                                         /* no light sensor on this model */

    /* No speaker and no amplifier: what it plays goes out through the line out (the CS42526's DAC, with the
       Ext_Speaker_Amp_Switch off) or the SPDIF transmitter.  The volume is Android's music stream
       (audio_android.c), whose curve is not measured on this model yet: the Echo Dot 2's stands in
       (devices/README.md "Volume curve", PLAN.md; tools/vol-curve.py is how to measure it). */
    .volume_curve = board_vol_dot2,
    /* The music output's latency is not measured here either - the latency station needs a second Echo's microphone
       beside the unit (docs/sendspin-latency.md) - so 70 ms stands in (PLAN.md). */
    .music_latency_ms = 0,
    /* Amazon's call path (audio_android.c "a call as stock's calls have it") is of no use on a model with no
       microphone: a hands-free unit could play the far end out of its line out and send nothing back.  Phone calls over
       Bluetooth therefore stay off here, and with them the SCO paths: the BTCVSD capture and playback devices are there
       (as on cupcake), but nothing was measured, so .sco/.sco_route/.bt_sco_cmd are left unset rather than copied. */
};
