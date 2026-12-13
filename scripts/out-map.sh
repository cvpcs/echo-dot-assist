#!/bin/sh
# Which physical port of the Echo Link Amp (kyanite) answers for which route control - docs/re-kyanite.md "Outputs".
#
# Android only knows three output sinks on this model (Speaker, Wired Headphones, Wired Headset), all fed by one
# "primary output" mixPort (system/etc/audio_policy_configuration.xml), so the choice of jack is made inside Amazon's
# HAL out of ALSA controls whose names do not say which jack they feed: CS42526 AOUT1/AOUT2/AOUT3,
# Ext_Speaker_Amp_Switch, CS8422 SDOUT1/SDOUT2 Mute (the SPDIF transmitter the HAL itself drives). Amazon's own
# mixer_paths.xml speaks of "LINEOUT Mux" and "HPOUT Mux", but this board's kernel exposes neither, so which jack is
# which can only be settled by listening while each control moves. That is what this does: it changes one control at a
# time, asks what you heard, and puts every control back where it was.
#
#   scripts/out-map.sh              play something first (Music Assistant, a phone...), then walk the controls
#   scripts/out-map.sh --read       change nothing: the card as it is now, Android's route, and 25 s of events from the
#                                   headphone jack - plug the jack in and pull it out while it counts
#   scripts/out-map.sh --list       just print every control of the sound card
#
# Nothing is pushed to the Echo and no partition is written: stock /system/bin/tinymix moves the controls, and Ctrl-C
# restores what this script changed before it leaves. Results land in device-logs/out-map-<time>/results.md - paste
# that into the issue. Keep the Echo's own volume moderate first: opening an output can bring a port to life at
# whatever level it holds (AOUT2 is at 0 now, AOUT1 and AOUT3 at 255).
cd "$(dirname "$0")/.." || exit 1
. scripts/lib/device.sh; device_load adb
[ "$DEVICE" = kyanite ] || die "the controls this walks are the Echo Link Amp's; the Echo on adb is a $DEVICE"
command -v tinymix > /dev/null 2>&1    # only asked of the Echo, silence here is fine

OUT=device-logs/out-map-$(date +%H%M%S); mkdir -p "$OUT" || die "cannot write $OUT"
R="$OUT/results.md"; CHANGES="$OUT/changes.txt"; : > "$CHANGES"
TAB=$(printf '\t')

shm() { adb shell "$1" 2>/dev/null | tr -d '\r'; }        # one command on the Echo, no CRLF; $ inside it is the Echo's
N=$(shm "tinymix -D 0" | sed -n 's/^Number of controls: *//p')
[ -n "$N" ] || die "tinymix answers nothing on the Echo (sound card up? adb root?)"

# every control as "numid<tab>name<tab>value", read one at a time: in the listing the name column and its value run
# together, while "tinymix -D 0 N" prints one control per line. That line is not one format, though (tinyalsa):
#   BOOL  Playback State: Off
#   INT   CS42526 Volume Control AOUT1: 255 255 (range 0->255)
#   BYTE  DL1 Timestamp:6fb650173a000000                      <- no space after the colon at all
#   ENUM  AIN Mux:    INT ADC    >EXT ADC                     <- every item, the current one marked with '>'
all_ctrls() {
    shm 'i=0; while [ $i -lt '"$N"' ]; do tinymix -D 0 $i; i=$((i+1)); done' | awk '
        { c = index($0, ":"); if (!c) next
          name = substr($0, 1, c - 1); sub(/[ \t]+$/, "", name); rest = substr($0, c + 1)
          if (rest ~ /^\t/ || rest ~ /\t>/) {                        # ENUM: a > marks the item in use
              v = ""; n = split(rest, it, "\t")
              for (i = 1; i <= n; i++) { t = it[i]; sub(/^>/, "", t); if (it[i] ~ /^>/) v = t }
          } else {
              v = rest; sub(/^[ \t]+/, "", v); sub(/[ \t]*\(range[^)]*\)[ \t]*$/, "", v); sub(/[ \t]+$/, "", v)
          }
          printf "%d\t%s\t%s\n", NR - 1, name, v }'
}
ctl_num() { printf '%s\n' "$CTRLS" | awk -F'\t' -v w="$1" '$2 == w { print $1; exit }'; }
ctl_val() { printf '%s\n' "$CTRLS" | awk -F'\t' -v w="$1" '$2 == w { print $3; exit }'; }
ctl_type() { printf '%s\n' "$CTRLS" | awk -F'\t' -v w="$1" '$2 == w { print $4; exit }'; }

# what to hand tinymix for a value as it is shown: this tinyalsa takes strings only for ENUM items - setting a BOOL by
# name answers "Error: only enum types can be set with strings" - so a BOOL moves by 0/1 and an INT by its numbers
set_arg() {
    if [ "$1" = BOOL ]; then
        case $2 in On) echo 1; return ;; Off) echo 0; return ;; esac
    fi
    printf '%s\n' "$2"
}

VALS=$OUT/controls.values; TYPES=$OUT/controls.types
all_ctrls > "$VALS"
# the type of every control, from the listing's own table: its first three columns are tab-clean (the fourth runs a
# name and its value together, which is why values come from the single-control reads above)
shm "tinymix -D 0" | awk -F'\t' '$1 ~ /^[0-9]+$/ && $2 != "" { printf "%s\t%s\n", $1, $2 }' > "$TYPES"
CTRLS=$(awk -F'\t' 'NR==FNR { t[$1] = $2; next } { printf "%s\t%s\t%s\t%s\n", $1, $2, $3, t[$1] }' "$TYPES" "$VALS")
printf 'numid\tcontrol\tvalue\ttype\n%s\n' "$CTRLS" > "$OUT/controls.before"

restore() {                             # what this script set, in the order it set it, back to the value it had
    [ -s "$CHANGES" ] || return 0
    while IFS="$TAB" read -r num val; do
        [ -n "$num" ] && shm "tinymix -D 0 $num $val" > /dev/null
    done < "$CHANGES"
}
ctl_now() {          # one control's value, in the same form all_ctrls prints them
    shm "tinymix -D 0 $1" | awk '
        { c = index($0, ":"); if (!c) { print "?"; exit }
          rest = substr($0, c + 1)
          if (rest ~ /^\t/ || rest ~ /\t>/) {                       # ENUM: a > marks the item in use
              v = ""; n = split(rest, it, "\t")
              for (i = 1; i <= n; i++) { t = it[i]; sub(/^>/, "", t); if (it[i] ~ /^>/) v = t }
          } else {
              v = rest; sub(/^[ \t]+/, "", v); sub(/[ \t]*\(range[^)]*\)[ \t]*$/, "", v); sub(/[ \t]+$/, "", v)
          }
          print v }'
}
ctl_type_num() { printf '%s\n' "$CTRLS" | awk -F'\t' -v n="$1" '$1 == n { print $4; exit }'; }
ctl_name_num() { printf '%s\n' "$CTRLS" | awk -F'\t' -v n="$1" '$1 == n { print $2; exit }'; }

finish() {
    restore
    all_ctrls > "$OUT/controls.after"
    # What this script touched is checked control by control, in the form it was written in. The whole card cannot be
    # compared with itself: two of this card's controls are timestamps the codec rewrites on every read (numids 10 and 11
    # answer a hex number that moves by itself), so a card-wide diff would cry "not restored" on a run - like --read -
    # that never touched anything.
    LEFT=""
    if [ -s "$CHANGES" ]; then
        while IFS="$TAB" read -r num val; do
            [ -n "$num" ] || continue
            now=$(set_arg "$(ctl_type_num "$num")" "$(ctl_now "$num")")
            [ "$now" = "$val" ] || LEFT="$LEFT $(ctl_name_num "$num")"
        done < "$CHANGES"
        RESTORED="yes"; [ -n "$LEFT" ] && RESTORED="NO - still different:$LEFT"
    else
        RESTORED="nothing was changed"
    fi
    {   echo; echo "Every control back where it started: $RESTORED"
        echo
        echo "Attach this folder (or paste the answers above) to the issue. Thank you."
    } >> "$R"
    echo; echo "results: $R   (controls as they were: $RESTORED)"
    exit 0
}
trap finish INT TERM

shm_err() { adb shell "$1" | tr -d '\r'; }        # as shm, but the Echo's complaints reach the terminal (refused write)

ask() {                       # ask "<what to listen for>" <control name> <values to set>: one step, undone at the end
    [ -n "$(ctl_num "$2")" ] || { echo "skipping $2: this card does not have it"; return 0; }
    printf '\n=== %s [%s]: %s -> %s\n%s\n' "$2" "$(ctl_type "$2")" "$(ctl_val "$2")" "$3" "$(printf '%s' "$1" | fmt -w 78)"
    printf '    a RCA line out   b speaker terminals   c headphone jack   d coaxial   e optical   f nothing   ? unsure\n'
    printf '    (several letters if more than one port did it)\nanswer: '; read -r a || a=f
    printf 'note (Enter to skip): '; read -r n || n=
    echo "| \`$2\` | \`$(ctl_val "$2")\` | \`$3\` | ${a:-f} | ${n-} |" >> "$R"
    t=$(ctl_type "$2"); v=$(set_arg "$t" "$3"); was=$(set_arg "$t" "$(ctl_val "$2")")
    printf '%s\t%s\n' "$(ctl_num "$2")" "$was" >> "$CHANGES"     # what to put back, read before it is touched
    shm_err "tinymix -D 0 $(ctl_num "$2") $v" > /dev/null
    printf '    now: %s\n' "$(shm "tinymix -D 0 $(ctl_num "$2")" | sed 's/^[^:]*:[ ]*//; s/(range[^)]*)*//; s/[ \t]*$//')"
}

if [ "$1" = --list ]; then printf '%s\n' "$CTRLS" | awk -F'\t' '{ printf "%4s  %-6s %-40s %s\n", $1, $4, $2, $3 }'; exit 0; fi

{   echo "# Which port is which on the Echo Link Amp (kyanite)"
    echo
    echo "- Echo: $(shm 'getprop ro.product.device') / firmware $(shm 'getprop ro.build.display.id'), `date -Is`"
    echo "- Android's output device for music now:$(shm "dumpsys audio | sed -n '/STREAM_MUSIC/,/Devices:/p' | grep -m1 'Devices:'")"
    echo
    echo 'Let something keep playing through the Echo while you answer (Music Assistant on another player is ideal:'
    echo 'then every port is fed at once and you only say which ones spoke). One letter per step is enough.'
    echo
    echo "| control | was | set to | heard from | note |"
    echo "|---|---|---|---|---|"
} > "$R"

if [ "$1" = --read ]; then
    {   echo; echo "Nothing changed (--read): the card and Android's route as they stand."
        echo
        echo '```'; printf '%s\n' "$CTRLS"; echo '```'
    } >> "$R"
    echo ">>> 25 s, nothing is changed: plug a 3.5 mm plug into the headphone jack, wait two seconds, pull it out"
    # ACCDET by name, not by number: which eventN it is depends on the order drivers probed (this unit: event0)
    ACC=$(adb shell 'for f in /sys/class/input/event*; do if [ "$(cat $f/device/name 2>/dev/null)" = ACCDET ]; then basename $f; break; fi; done' 2>/dev/null | tr -dc 0-9)
    [ -n "$ACC" ] || { echo "    the card names no ACCDET device; nothing to record"; ACC=; }
    [ -n "$ACC" ] && timeout 25 adb shell getevent -t -l /dev/input/event$ACC > "$OUT/accdet.txt" 2>&1
    lines=$(grep -c . "$OUT/accdet.txt" 2>/dev/null)
    echo "    ${lines:-0} event lines -> $OUT/accdet.txt"
    echo "| \`headphone jack (plug in/out)\` | | | | see accdet.txt |" >> "$R"
    finish
fi

echo "The card has $(printf '%s\n' "$CTRLS" | wc -l) controls ($OUT/controls.before). The ones that can pick a port:"
printf '%s\n' "$CTRLS" | awk -F'\t' '$2 ~ /AOUT|SHUTDOWN|Amp_Switch|SDOUT|CS8422|Mux/ { printf "  %3s  %-6s %-40s %s\n", $1, $4, $2, $3 }'
echo
echo "Is music playing through the Echo? Enter to start (Ctrl-C quits; nothing has been touched yet)."
read _ || exit 0

{   echo; echo 'One analogue output muted at a time says which jack each CS42526 output feeds.'
    echo
} >> "$R"

ask "Mute one analogue output: which port LOST its sound? (f = nothing went silent, so this output feeds no jack you can hear.)" "CS42526 Volume Control AOUT1" "0 0"
ask "Bring it back to where it was." "CS42526 Volume Control AOUT1" "$(ctl_val 'CS42526 Volume Control AOUT1')"
ask "The other pair now: which port goes silent?" "CS42526 Volume Control AOUT3" "0 0"
ask "And back." "CS42526 Volume Control AOUT3" "$(ctl_val 'CS42526 Volume Control AOUT3')"
ask "AOUT2 sits at 0. Open it: does a port that was silent START making sound?" "CS42526 Volume Control AOUT2" "255 255"
ask "Close it again." "CS42526 Volume Control AOUT2" "0 0"
ask "The external speaker amp: does a relay click, and do the screw terminals come alive?" "Ext_Speaker_Amp_Switch" "On"
ask "And off again." "Ext_Speaker_Amp_Switch" "$(ctl_val 'Ext_Speaker_Amp_Switch')"
ask "The CS8422 is the SPDIF transmitter. Mute its first output: does a coaxial or optical port stop carrying sound? (No way to look at it? Answer f and say so in the note - we will read the lock off a receiver instead.)" "CS8422 SDOUT1 Mute" "On"
ask "Unmute it." "CS8422 SDOUT1 Mute" "Off"
ask "The transmitter's second output." "CS8422 SDOUT2 Mute" "On"
ask "Back." "CS8422 SDOUT2 Mute" "Off"

{   echo; echo 'Android has three sinks here and switches between them itself when ACCDET reports a plug, so the'
    echo 'headphone jack needs one answer of its own: when you plug headphones in, does the sound move to them by'
    echo 'itself, and do the other ports go quiet? (`scripts/out-map.sh --read` records the events too.)'
    echo
} >> "$R"
printf 'what happened when you plugged the jack in (Enter = have not tried it now): '; read -r n || n=
echo "| \`headphone jack\` | | | | ${n-} |" >> "$R"

finish

