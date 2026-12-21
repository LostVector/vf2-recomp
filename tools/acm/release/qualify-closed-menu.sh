#!/bin/sh
set -eu
. /tmp/save-ui-arm-a/recipes/arm-a-env.sh
cd /tmp/acm-save-ui
root=/tmp/save-ui-arm-a/fixture
runtime=/work/vf2-recomp/build/acm/runtime
stock=/tmp/r337-n31/dry/nand-root/usr/lib
case "$1" in
    daytona)
        baseline="/tmp/save-ui-release/reference-daytona/daytona-acm"
        exe="/tmp/save-ui-release/candidate-daytona/daytona-acm"
        rom=/tmp/vf2-r287-daytona.zip
        export DAYTONA_STOCK_OVERLAY=1
        ;;
    vf2)
        baseline="/tmp/arm-a-preserved"
        exe="/tmp/save-ui-arm-a/build/vf2-acm"
        rom=/work/vf2-recomp/roms/vf2.zip
        export VF2_STOCK_HOST=1
        ;;
esac
work="/tmp/save-ui-arm-a/replay-$1"
mkdir -p "$work"
cat >"$work/controls.events" <<'EOS'
180 60 1
181 60 0
240 59 1
241 59 0
440 106 1
443 106 0
485 30 1
490 30 0
540 105 1
546 105 0
605 44 1
608 44 0
625 46 1
628 46 0
EOS
export VF2_PIPELINE_RENDER=1 ACM_STICK_CONTROLS=1
export VF2_SOUND_FAST_RAM=1 VF2_SOUND_FAST_ROM=1 VF2_SOUND_CYCLE_SAMPLE_INDEX=1
run() {
    name=$1 binary=$2
    PANEL_EVENTS="$work/controls.events" ACM_STEER_RECEIPT="$work/$name.steering" \
    VF2_FRAME_TRACE="$work/$name.csv" \
        qemu-arm-static -cpu cortex-a7 -E LD_PRELOAD="$root/evdev.so" \
        "$runtime/ld-linux-armhf.so.3" --library-path "$runtime:$stock:/tmp/r337-n31/dry/nand-root/lib" \
        "$binary" "$rom" --no-sound-board --detached-audio muted --frames 640 >"$work/$name.log" 2>&1
}
run installed "$baseline"
run unarmed "$exe"
ACM_PAUSE_MENU=1 run armed "$exe"
grep 'state hash:' "$work/unarmed.log" >"$work/unarmed.hash"
grep 'state hash:' "$work/armed.log" >"$work/armed.hash"
cmp "$work/unarmed.hash" "$work/armed.hash"
if [ "$1" = daytona ]; then
    cmp "$work/unarmed.steering" "$work/armed.steering"
    cmp "$work/installed.steering" "$work/armed.steering"
fi
grep 'state hash:' "$work/installed.log" >"$work/installed.hash"
cmp "$work/installed.hash" "$work/armed.hash"
printf 'Same-tree input replay with pause disabled vs enabled: equal hashes (%s)\n' "$1"
for name in installed unarmed armed; do
    printf '%s\n' "$name"
    grep 'state hash:' "$work/$name.log"
done
