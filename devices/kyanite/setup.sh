# Guided installation for the Echo Link Amp (kyanite), run by scripts/setup.sh (bash, from the repository root, with
# device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to this file.
# cupcake's path on donut's chip: unlock and boot TWRP by hand as the XDA thread says, Amazon's firmware into both A/B
# slots (which wipes what the Echo collected), donut's boot-root, then build, lock down, join Wi-Fi and install from the
# running OS.  Nothing is soldered: the Amp's micro-USB socket carries data - but unlike the Echo Input it does not run
# from it, so its own power adapter stays in where a Dot may live off the PC's port for an hour.
# Each step_<id> returns non-zero when it did not finish; the runner then offers retry, skip or quit.  A step checks
# first whether its result is there already, so a rerun (or work done by hand) passes through quietly.

# R0rt1z2's Echo Link Amp thread: his to write, and it is not up yet (2026-12-11), so no address is pinned - put it here
# when it is.  An empty XDA does not break this path: unlock_thread says the thread is not published instead of printing
# an empty link, twrp_or_unlocked still takes an Amp that reaches TWRP or an unlocked Fire OS any other way, and an Amp
# rooted already skips these three steps (ROOTED_SKIP below).  Nothing here runs an unlock, unpacks one or retells its
# steps either way - not while there is a thread to read, and not before there is one either.
XDA=
XDA_DONUT=https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-dot-3rd-gen-2018-donut.4801400/
UNLOCK=kamakiri-kyanite         # the MT8167 family's name for it (kamakiri-donut, kamakiri-cupcake); change it here if his thread calls it otherwise
NDK=toolchain/android-ndk-r21e
NDK_URL=https://dl.google.com/android/repository/android-ndk-r21e-linux-x86_64.zip

STEPS="
tools|Tools on this PC
files|Downloads
udev|USB access for the unlock
unlock|Unlock, boot TWRP
flash|Stock firmware into both slots
root|Root
build|Build
network|Lock down, join Wi-Fi
install|Install
"
ROOTED_SKIP="udev unlock flash root"        # done on an Echo that is rooted already (scripts/setup.sh asks)
NOTES=(
    "The USB cable may go back to a power adapter - but this model runs from that adapter, not from the PC's port: it stays in whenever the Amp is on."
    "adb over Wi-Fi is closed: scripts/adb-wifi.sh <echo-ip> (or debug access on the settings page, http://<echo-ip>:28931/) opens it for 30 min."
    "Updates: git pull, then DEVICE=kyanite scripts/ota-push.sh <echo-ip> - DEVICE because a push talks to the Echo over Wi-Fi and cannot ask it what model it is."
    "No speaker and no microphones: what it plays goes out of its line out or SPDIF jack at Android's music volume (turn the amplifier up first), and Home Assistant's wake word listens by default. The same Line In jack is its ears and, on the Music page (off by default), a source for Music Assistant - one recorder feeds both."
    "\"Download from Amazon\" has nothing for this model to take: this firmware carries no wake word, whisper or sound-detection models at all (no libpryon.so). A wake word heard on the Echo itself means a wake word plugin there."
    "The knob on the front turns the volume (its press reports nothing on this unit); which rear socket answers for which output control is found out by ear with scripts/out-map.sh - --read first, it changes nothing."
)

slot() { ashell bcbtool get_active | tr -d " \n"; }

step_tools() {
    command -v curl > /dev/null || need_tools curl || return 1
    build_mode || return 1
    # python3 for otatool.py and payload_dump.py; what the unlock needs on this PC is the XDA thread's to say (step_unlock)
    if [ "$BUILD_MODE" = prebuilt ]; then need_tools adb python3 unzip curl sha256sum || return 1; return 0; fi
    need_tools adb python3 make cc unzip debugfs curl sha256sum || return 1
    space_ahead 3000                # its system image is ~670 MB unpacked (/vendor inside it); the NDK comes on top of that
}

step_files() {
    local need=()
    # a rooted Echo needs the firmware only to build against.  The unlock's files are not asked for here: the XDA thread
    # says which (step_unlock).  No public link is pinned for this package yet, so its exact name and checksum - both in
    # device.conf - are what to look for wherever it is taken from
    rooted_already && { [ "$BUILD_MODE" = prebuilt ] || [ -d $FW/rootfs/system/lib ]; } ||
        need+=($FW/$FIRMWARE_FILE $FIRMWARE_SHA256 \
            "Fire OS $FIRMWARE_ID for the Echo Link Amp: $FIRMWARE_FILE, checksum $FIRMWARE_SHA256 (the file $DDIR/README.md names)")
    need_files "${need[@]}" || return 1
    [ "$BUILD_MODE" = prebuilt ] && return 0          # nothing to build with
    if [ -x $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang ]; then ok "Android NDK r21e"; else
        mkdir -p toolchain
        need_space $NDK_MB "The Android NDK" || return 1
        TASK_NOTE="du -h toolchain/ndk.zip | cut -f1" task "Downloading Android NDK r21e (1 GB)" curl -fsSL -o toolchain/ndk.zip $NDK_URL &&
            task "Unpacking the NDK" unzip -q -o toolchain/ndk.zip -d toolchain && rm -f toolchain/ndk.zip || return 1
    fi
}

# lets the unlock reach the Echo without sudo, and keeps ModemManager from probing the bootrom's serial port mid-handshake
step_udev() { udev_rules; }      # scripts/lib/setup.sh

# The unlock is run by hand as its thread says (scripts/lib/setup.sh unlock_thread says why).  Until that thread exists,
# this step is the same wait with nothing to name: an Amp brought to TWRP some other way passes here, and one that is not
# gets the honest word rather than a link that 404s.
step_unlock() {
    twrp_or_unlocked; case $? in 0) return 0;; 2) return 1;; esac
    [ -n "$WINDOWS" ] && { unlock_elsewhere; [ -n "$DRY" ]; return; }       # Windows: on adb at the start (setup.sh), not now
    unlock_thread $UNLOCK "TWRP is running on the Echo" \
        "How this model is started into recovery is the thread's to say - do not guess at a key combination: its front" \
        "panel is an endless encoder and one button that Amazon never mapped, so what works on a Dot need not here." \
        "" \
        "Keep the Amp on its own power adapter through the unlock. USB does not run it, and losing power while a payload" \
        "is going in is the worst thing that can happen to this step." || return 1
    [ -n "$DRY" ] || twrp_or_unlocked
}

# Amazon's own package into both slots, as donut's and cupcake's: TWRP installs it into the inactive one and makes it the
# active one, so a second install goes into the other.  /data is wiped with it (the old system's app updates would
# otherwise run over the downgraded /system) - which is what a fresh start here means.
step_flash() {
    local s0 s1 s2
    wait_adb recovery || return 1
    twrp_check || return 1
    task "Wiping cache and data" adb shell 'twrp wipe cache && twrp wipe data' || return 1
    task "Copying the firmware to the Echo" adb push $FW/$FIRMWARE_FILE /sdcard/update.zip || return 1
    [ -n "$DRY" ] || s0=$(slot)
    task "Flashing the first slot" adb shell twrp install /sdcard/update.zip || return 1
    # TWRP makes the slot it flashed the active one (donut, 2026-09-25: this chip's family, echo-mt8167).  Switching back
    # by hand would put the second install into the same slot and leave Amazon's newer firmware in the other.
    [ -n "$DRY" ] || { s1=$(slot); [ "$s1" != "$s0" ] || { fail "active slot is still $s0 after the install; stop here ($DDIR/README.md, step 1)"; return 1; }; }
    task "Restarting TWRP" adb reboot recovery || return 1
    [ -n "$DRY" ] || sleep 5
    wait_adb recovery || return 1
    task "Flashing the second slot" adb shell twrp install /sdcard/update.zip || return 1
    [ -n "$DRY" ] || { s2=$(slot); [ "$s2" != "$s1" ] || { fail "the second install went into slot $s1 again"; return 1; }; }
    task "Restarting TWRP" adb reboot recovery
}

step_root() {
    # donut's boot-root does its work on this firmware: verity off, buildvariant userdebug on the command line and permissive
    # su is what the unit read on 2026-12-07 reported (docs/re-kyanite.md) - cupcake takes the same zip for the same reason
    { [ -n "$DRY" ] || ! root_adb; } && info "The Echo Link Amp takes the Echo Dot 3's boot-root.zip: that is the thread below."
    root_thread $XDA_DONUT "" || return 1
    # online with Amazon it would update itself, and an update can close the hole the unlock uses
    warn "Do not set the Echo up with the Alexa app."
}

step_build() {
    # the firmware's libraries are only needed to link against
    if [ "$BUILD_MODE" != prebuilt ] && [ ! -d $FW/rootfs/system/lib ]; then
        # rdump does not create its target, and debugfs exits 0 whatever happens: the result is checked by hand (issue #4).
        # This image keeps /vendor inside the system partition, so rootfs/system holds both (devices/kyanite/README.md)
        task "Unpacking the firmware" sh -c "unzip -o -q $FW/$FIRMWARE_FILE payload.bin -d $FW &&
            python3 tools/payload_dump.py $FW/payload.bin $FW/images && mkdir -p $FW/rootfs &&
            debugfs -R 'rdump / $FW/rootfs' $FW/images/system.img && [ -d $FW/rootfs/system/lib ]" || return 1
    fi
    # no kernel_tools here: Wi-Fi motion has no module for this model yet (device.conf KMOD is empty)
    magiskpolicy_get || return 1
    if [ "$BUILD_MODE" = prebuilt ]; then task "Downloading the release build of this commit" build_binaries || return 1
    else task "Building" build_binaries || return 1; fi
    wait_adb device || return 1
    task "Checking the Echo's firmware" sh -c 'out=$(scripts/probe.sh) && echo "$out" && ! echo "$out" | grep -q DIFFERENT' ||
        { fail "the Echo runs another firmware than $FIRMWARE_ID: redo the firmware step"; return 1; }
}

step_network() {
    wait_adb device || return 1
    task "Copying hassmic to the Echo" scripts/deploy.sh || return 1
    network_lock || return 1
    # before the Echo is online: Alexa's apps and Amazon's setup off (noted for alexa-on.sh), Android told setup is done.
    # amazon.speech.sim is the one proved necessary to stop on this model: from boot it holds the Line In recorder that
    # hassmic needs (docs/re-kyanite.md).  The install's satellite start runs this again, and finds nothing left to do
    task "Switching off Alexa's apps and Amazon's setup" sh -c 'adb shell sh /data/local/hassmic/alexa-off.sh;
        [ "$(adb shell settings get global device_provisioned | tr -d "\r")" = 1 ]' || return 1
    network_wifi                            # the Wi-Fi belongs to Android's WifiService here (device.conf ANDROID=1)
}

step_install() {
    magiskpolicy_get || return 1            # again: the build step may have been skipped
    install_satellite
}

