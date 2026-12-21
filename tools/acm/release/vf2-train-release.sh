#!/bin/sh
# A changed machine/render source needs fresh GCC profiles.
set -eu
recipes=$(cd "$(dirname "$0")" && pwd)
tree=$(cd "$1" && pwd)
out=$(cd "$2" && pwd)
cd "$tree"
archive=${VF2_RELEASE_ARCHIVE:-/tmp/vf2-r287-src}
zstd=${ACM_ZSTD_ROOT:-/tmp/r327-zstd/arm/usr}
runtime=${ACM_RUNTIME:-/work/vf2-recomp/build/acm/runtime}
stock=${ACM_STOCK_ROOT:-/tmp/r337-n31/dry/nand-root}
rom=${VF2_TRAIN_ROM:-/work/vf2-recomp/roms/vf2.zip}
dural=${VF2_TRAIN_STATE:-/tmp/r312/dural-input.checkpoint}
inputs=${VF2_TRAIN_INPUTS:-/tmp/r324/dural-inputs.txt}
profiles="$out/profiles"
mkdir -p "$profiles" build/gen build/acm
ln -sfn "$archive/build/acm/deps" build/acm/deps
ln -sfn "$archive/build/acm/stock" build/acm/stock
for file in vf2_tgp.inc vf2_tgp_blocks.inc vf2_tgp_matrix_timing.inc; do
    ln -sfn "$archive/build/gen/$file" "build/gen/$file"
done

units='src/machine/model2a src/rec/i960_native third_party/mame/m68000/m68000 third_party/mame/m68000/m68000-sdf third_party/mame/m68000/m68000-sdp src/gpu/gpu3d_gles2'
build() {
    mode=$1
    # GCC keys the profiles by object path. Use the same path for both passes.
    objects="$out/generate-objects"
    binary="$out/$mode"
    rules="$out/$mode.mk"
    libs=
    mkdir -p "$binary"
    : >"$rules"
    if [ "$mode" = generate ]; then libs=-lgcov; fi
    for unit in $units; do
        rm -f "$objects/$unit.o"
        if [ "$mode" = generate ]; then
            rm -f "$profiles$objects/$unit.gcda"
            flags="-fprofile-generate=$profiles -fprofile-update=atomic"
        else
            sample="$profiles$out/generate-objects/$unit.gcda"
            test -s "$sample" || { echo "Missing profile $sample" >&2; exit 2; }
            flags="-fprofile-use=$profiles -fprofile-correction -fprofile-partial-training -Werror=coverage-mismatch -Werror=missing-profile"
        fi
        printf '%s: override CXXFLAGS += -fprofile-prefix-path=%s %s\n' "$objects/$unit.o" "$objects" "$flags" >>"$rules"
    done
    make -j"${JOBS:-8}" -f Makefile -f "$rules" OBJ="$objects" BIN="$binary" VF2_SCSP_ACCEL=1         CXX='arm-linux-gnueabihf-g++ -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard'         CXXFLAGS="-std=c++20 -O3 -g1 -DNDEBUG -ffp-contract=off -Isrc/core/shim_include -Ibuild/acm/deps/include -I$zstd/include -ffunction-sections -fdata-sections -DVF2_SCSP_ACCEL -Ibuild/gen"         LDLIBS="build/acm/deps/lib/libz.a -static-libstdc++ -static-libgcc -pthread -latomic -Wl,--gc-sections -Wl,--export-dynamic-symbol=pthread_create -Wl,-Map,$out/$mode.map $libs"         ACM_LIBS='build/acm/stock/libMali.so build/acm/stock/libasound.so.2'         ACM_CHECKPOINT_LIBS="$zstd/lib/arm-linux-gnueabihf/libzstd.a" GPU3D=none "$binary/vf2-acm-tgp"
}

if [ "${VF2_REUSE_PROFILE:-0}" != 1 ]; then
    build generate
    : >"$out/empty.events"
    export PANEL_EVENTS="$out/empty.events" VF2_PIPELINE_RENDER=1 VF2_CAMERA_PACKETS=1 VF2_GPU_CANVAS=1
    export VF2_SOUND_FAST_RAM=1 VF2_SOUND_FAST_ROM=1 VF2_SOUND_CYCLE_SAMPLE_INDEX=1 VF2_CHECK_WARMUP=0
    if [ -f src/host/vf2_mali_worker.h ]; then
        . "$recipes/arm-a-env.sh"
        sh "$recipes/build-qualification-fixture.sh" "$tree" "$out"
    else
        cp tools/acm/check-daytona-evdev.c "$out/evdev.c"
        printf '\n%s\n' 'unsigned eglSwapBuffers(ptr d,ptr s){return 1;}' >>"$out/evdev.c"
        arm-linux-gnueabihf-gcc -O2 -shared -fPIC -o "$out/evdev.so" "$out/evdev.c" -ldl
    fi
    qemu-arm-static -cpu cortex-a7 -E LD_PRELOAD="$out/evdev.so" "$runtime/ld-linux-armhf.so.3"         --library-path "$runtime:$stock/usr/lib:$stock/lib" "$out/generate/vf2-acm-tgp" "$rom"         --uncapped --no-sound-board --detached-audio muted --load-state "$dural"         --script "$inputs" --frames 5103 >"$out/train.log" 2>&1
fi
build use
grep -F "$out/generate-objects/src/core/mb86233_aot.o" "$out/use.map" >/dev/null
arm-linux-gnueabihf-strip --strip-all -o "$out/vf2-acm" "$out/use/vf2-acm-tgp"
