#!/bin/sh
set -eu
. /tmp/save-ui-arm-a/recipes/arm-a-env.sh
root=/tmp/save-ui-arm-a
runtime=/work/vf2-recomp/build/acm/runtime
stock=/tmp/r337-n31/dry/nand-root
out=${ACM_DURAL_OUTPUT:-"$root/replay-dural"}
mkdir -p "$out"
export PANEL_EVENTS="$root/build/empty.events"
export VF2_PIPELINE_RENDER=1 VF2_CAMERA_PACKETS=1 VF2_GPU_CANVAS=1 VF2_CHECK_WARMUP=0
export VF2_SOUND_FAST_RAM=1 VF2_SOUND_FAST_ROM=1 VF2_SOUND_CYCLE_SAMPLE_INDEX=1
for variant in ${ACM_DURAL_ORDER:-reference candidate}; do
    unset ACM_PAUSE_MENU
    binary=/tmp/arm-a-preserved
    if [ "$variant" = candidate ]; then
        export ACM_PAUSE_MENU=1
        binary="$root/build/vf2-acm"
    fi
    VF2_FRAME_TRACE="$out/$variant.csv" qemu-arm-static -cpu cortex-a7 \
        -E LD_PRELOAD="$root/fixture/evdev.so" "$runtime/ld-linux-armhf.so.3" \
        --library-path "$runtime:$stock/usr/lib:$stock/lib" "$binary" \
        /work/vf2-recomp/roms/vf2.zip --uncapped --no-sound-board --detached-audio muted \
        --load-state /tmp/r312/dural-input.checkpoint --script /tmp/r324/dural-inputs.txt \
        --frames 5103 >"$out/$variant.log" 2>&1
    grep 'state hash:' "$out/$variant.log" >"$out/$variant.hash"
done
cmp "$out/reference.hash" "$out/candidate.hash"
