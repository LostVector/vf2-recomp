#!/bin/sh
set -eu
test "$#" = 2 || { echo "usage: $0 <source-tree> <output-directory>" >&2; exit 2; }
tree=$(cd "$1" && pwd)
mkdir -p "$2"
out=$(cd "$2" && pwd)
archive=${VF2_RELEASE_ARCHIVE:-/tmp/vf2-r287-src}
zstd=${ACM_ZSTD_ROOT:-/tmp/r327-zstd/arm/usr}
cc='arm-linux-gnueabihf-g++ -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard'
if [ -f "$tree/src/host/acm_main-r337p.cpp" ]; then
    # Rebuild the shipped host against its archived renderer headers on a copy.
    scratch=$(mktemp -d "$out/reference.XXXXXX")
    cp -a "$tree/src" "$tree/third_party" "$scratch/"
    mkdir -p "$scratch/build/acm"
    ln -s "$archive/build/acm/deps" "$scratch/build/acm/deps"
    ln -s "$archive/build/gen" "$scratch/build/gen"
    for h in gpu2d gpu3d; do cp "/tmp/r333-$h.h" "$scratch/src/gpu/$h.h"; done
    cp /tmp/r335-egl_context.h "$scratch/src/host/egl_context.h"
    cp /tmp/arm-packet-profile.h "$scratch/src/host/arm_cpu_samples.h"
    flags="-std=c++20 -O3 -g1 -DNDEBUG -ffp-contract=off -Isrc/core/shim_include -Ibuild/acm/deps/include -I$zstd/include -ffunction-sections -fdata-sections -DVF2_SCSP_ACCEL -Ibuild/gen"
    (cd "$scratch"; $cc $flags -fdebug-prefix-map="$scratch=$archive" -c src/host/acm_main-r337p.cpp -o "$out/host.o")
    cd "$archive"
    model=/tmp/r337-model-pgo/obj/src/machine/model2a.o
    gpu=/tmp/r337-packet-pgo/generate/src/gpu/gpu3d_gles2.o
    sed -e "s@/tmp/r327-arm/model2a.o@$model@"         -e "s@build/acm/r287-obj-use/src/gpu/gpu3d_gles2.o@$gpu@"         -e "s@/tmp/r327-arm/acm_main.o@$out/host.o@"         -e "s@/tmp/r327-arm/vf2-acm@$out/vf2-unstripped@"         -e 's@$@ -Wl,-Map,'"$out"'/vf2.map@' /tmp/r327-arm/link.sh | sh
    sh /tmp/verify-profile-link.sh "$out/vf2.map" "$model" "$gpu"         build/acm/r287-obj-use/src/rec/i960_native.o         build/acm/r287-obj-use/third_party/mame/m68000/m68000.o         build/acm/r287-obj-use/third_party/mame/m68000/m68000-sdf.o         build/acm/r287-obj-use/third_party/mame/m68000/m68000-sdp.o
    arm-linux-gnueabihf-strip --strip-all -o "$out/vf2-acm" "$out/vf2-unstripped"
    printf '%s  %s\n' '305982ccbb1fc76ebd0bba04d99453370d23e8d3641c347f0c431fa1a028662e' "$out/vf2-acm" | sha256sum --check
else
    sh "$(dirname "$0")/vf2-train-release.sh" "$tree" "$out"
fi
sha256sum "$out/vf2-acm"
