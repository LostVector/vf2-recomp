#!/bin/sh
set -eu
recipe=$(cd "$(dirname "$0")" && pwd)
. "$recipe/arm-a-env.sh"
root=${ACM_SLOT_OUTPUT:-/tmp/save-ui-arm-a/slot-qualification}
runtime=${ACM_RUNTIME:-/work/vf2-recomp/build/acm/runtime}
stock=${ACM_STOCK_ROOT:-/tmp/r337-n31/dry/nand-root}
fixture=${ACM_FIXTURE:-/tmp/save-ui-arm-a/fixture/evdev.so}
mkdir -p "$root"
cat >"$root/pause.events" <<'EOS'
30 59 1
30 60 1
31 59 0
31 60 0
32 108 1
33 108 0
34 30 1
35 30 0
36 30 1
37 30 0
38 48 1
39 48 0
40 48 1
41 48 0
EOS
: >"$root/empty.events"

play() {
    exe=$1 rom=$2; shift 2
    if [ "$slot_game" = vf2 ]; then
        set -- --rotate 270 --no-sound-board --detached-audio speaker "$@"
    else
        set -- --uncapped --no-sound-board --detached-audio muted "$@"
    fi
    exec qemu-arm-static -cpu cortex-a7 -E LD_PRELOAD="${slot_preload:-$fixture}" "$runtime/ld-linux-armhf.so.3" \
        --library-path "$runtime:$stock/usr/lib:$stock/lib" \
        "$exe" "$rom" "$@"
}

slot_game=${1:-}
case "$slot_game" in
    daytona) exe=/tmp/save-ui-release/candidate-daytona/daytona-acm; rom=/tmp/vf2-r287-daytona.zip; export DAYTONA_STOCK_OVERLAY=1 ;;
    vf2) exe=${ACM_VF2_BINARY:-/tmp/save-ui-arm-a/build/vf2-acm}; rom=/work/vf2-recomp/roms/vf2.zip; export VF2_STOCK_HOST=1 ;;
    *) echo "Usage: $0 vf2|daytona" >&2; exit 2 ;;
esac

save=$(mktemp -d "$root/$1.XXXXXX")
echo "$save"
export ACM_STICK_CONTROLS=1 VF2_CHECK_WARMUP=0 VF2_PIPELINE_RENDER=1
# Exercise the live speaker worker with ALSA's null device on the PC.
printf 'pcm.!default { type null }\n' >"$save/asound.conf"
export ALSA_CONFIG_PATH="$save/asound.conf"
if [ "$1" = vf2 ]; then
    helpers="$recipe/../vf2-candidate"
    arm-linux-gnueabihf-gcc -shared -fPIC -O2 -o "$save/lcd-pace.so" "$helpers/lcd-pace.c" -ldl -pthread
    arm-linux-gnueabihf-gcc -shared -fPIC -O2 -DLCD_FIXTURE_NO_FORK \
        -o "$save/no-fork.so" "$recipe/fixture-lcd.c"
    cc -O2 -o "$save/lcd-guardian" "$helpers/lcd-guardian.c" "$recipe/fixture-lcd.c" \
        -Wl,--wrap=open,--wrap=mmap
    export LCD_FIXTURE_MMIO="$save/mmio"
    cc -O2 -DLCD_FIXTURE_INIT -o "$save/init-mmio" "$recipe/fixture-lcd.c"
    "$save/init-mmio" "$LCD_FIXTURE_MMIO"
fi

run_slot() {
    tag=$1 events=$2
    shift 2
    if [ "$1" = vf2 ]; then
        shift
        job="$save/$tag-display"
        mkdir "$job"
        : >"$job/lease"
        "$save/lcd-guardian" verify >>"$save/$tag.log" 2>&1
        (
            while [ ! -f "$job/go" ]; do sleep .01; done
            export R274_REQUEST="$job/request" R274_READY="$job/ready"
            export PANEL_EVENTS="$events"
            slot_preload="$save/lcd-pace.so:$save/no-fork.so:$fixture"
            play "$exe" "$rom" "$@"
        ) >>"$save/$tag.log" 2>&1 &
        game=$!
        "$save/lcd-guardian" on-session "$game" "$job/lease" "$job/log" \
            "$job/request" "$job/ready" >>"$save/$tag.log" 2>&1 &
        guardian=$!
        : >"$job/go"
        rc=0
        wait "$game" || rc=$?
        wait "$guardian" || return 1
        grep 'APPLY 03640320' "$job/log" || return 1
        grep 'RESTORE 033e0320 .*reason=game exited' "$job/log" || return 1
        "$save/lcd-guardian" verify || return 1
        return "$rc"
    fi
    shift
    (PANEL_EVENTS="$events"; export PANEL_EVENTS; play "$exe" "$rom" "$@") >"$save/$tag.log" 2>&1
}

ACM_PAUSE_MENU=1 ACM_PAUSE_SAVEDIR="$save" \
    run_slot pause "$root/pause.events" "$1" --frames 160 --nvram "$save/pause.nv"
test -s "$save/0000.png"
test -s "$save/0000.bin"
grep 'ACM_PAUSE' "$save/pause.log"
if [ "$slot_game" = vf2 ]; then grep 'Audio: 44100 Hz' "$save/pause.log"; fi
grep 'Slot checkpoint save: sound and pens ' "$save/pause.log"
if [ "$1" = vf2 ]; then
    cat >"$save/load.events" <<'EOS'
30 59 1
30 60 1
31 59 0
31 60 0
32 108 1
33 108 0
34 108 1
35 108 0
36 30 1
37 30 0
38 30 1
39 30 0
40 30 1
EOS
    load_status=0
    ACM_PAUSE_MENU=1 ACM_PAUSE_SAVEDIR="$save" \
        run_slot load "$save/load.events" "$1" --frames 55 --nvram "$save/load.nv" || load_status=$?
    test "$load_status" -eq 74
fi
run_slot resume "$root/empty.events" "$1" --frames 160 \
    --nvram "$save/resume.nv" --resume-slot "$save/0000.bin"
grep 'Resumed checkpoint at game frame ' "$save/resume.log"
if [ "$slot_game" = vf2 ]; then
    grep 'Audio: 44100 Hz' "$save/resume.log"
    grep -E 'Sound board at load: 68000 [1-9][0-9]* cycles' "$save/resume.log"
    grep 'SCSP: cycle-derived sample index' "$save/resume.log"
    if [ -n "${ACM_CABINET_SLOT:-}" ] && [ -n "${ACM_CABINET_STOP_FRAME:-}" ]; then
        run_slot cabinet "$root/empty.events" "$1" --frames "$ACM_CABINET_STOP_FRAME" \
            --resume-slot "$ACM_CABINET_SLOT"
        grep 'Resumed checkpoint at game frame ' "$save/cabinet.log"
    fi
fi
grep 'state hash:' "$save/pause.log" >"$save/pause.hash"
grep 'state hash:' "$save/resume.log" >"$save/resume.hash"
cmp "$save/pause.hash" "$save/resume.hash"
cat "$save/resume.hash"


if [ "$1" = vf2 ]; then
    # Close Resume with A while Left and Guard (X) are held. Add Punch
    # (B) while both remain held, then change direction and re-press X.
    cat >"$save/rearm.events" <<'EOS'
30 59 1
30 60 1
31 59 0
31 60 0
33 105 1
35 45 1
35 30 1
36 30 0
36 48 1
37 48 0
38 45 2
39 106 1
40 106 0
41 105 0
42 45 0
43 45 1
44 45 0
EOS
    (export PANEL_EVENTS="$save/rearm.events" VF2_TRACE_PANEL_PORTS=1 ACM_PAUSE_MENU=1
        play "$exe" "$rom" --frames 55) >"$save/rearm.log" 2>&1
    grep 'ACM_PAUSE closed' "$save/rearm.log"
    awk '
        /^panel event / { event=$3 }
        /^ACM_PANEL / && event >= 36 && event <= 44 && !seen[event]++ {
            split($3, fields, /[=,]/)
            want=event==36 ? "fe" : event==39 ? "bf" : event==43 ? "fb" : "ff"
            print "panel poll", event, "port 1", fields[3], "expected", want
            if (fields[3]!=want) bad=1
        }
        END {
            for (event=36; event<=44; event++)
                if (!seen[event]) bad=1
            exit bad
        }
    ' "$save/rearm.log"
fi
