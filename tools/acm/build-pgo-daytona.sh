#!/bin/sh
# Profile-guided build of the Daytona frontend, following the archive's
# two-stage procedure: train an instrumented binary on the device, merge the
# .gcda with gcov-tool, then rebuild with -fprofile-use.
#
#   sh tools/acm/build-pgo-daytona.sh generate   # instrumented for /run/daytona/trial/pgo
#   sh tools/acm/build-pgo-daytona.sh use        # consume build/daytona/pgo/data
#   sh tools/acm/build-pgo-daytona.sh control    # same flags, no profile
#
# The .gcda names are stripped to src#...#unit.gcda by -fprofile-prefix-path so
# the generate and use object directories do not have to match.
set -eu
cd "$(dirname "$0")/../.."
mode=${1:-use}
case "$mode" in generate|use|control) ;; *) echo 'Expected generate, use or control' >&2; exit 2 ;; esac
root=build/daytona/pgo
obj=$root/obj-$mode
bin=$root/bin-$mode
mkdir -p "$bin"
special=''
case "$mode" in
    generate) special="-fprofile-generate=/run/daytona/trial/pgo -fprofile-update=atomic" ;;
    use)      special="-fprofile-use=$PWD/$root/data -fprofile-correction -Werror=coverage-mismatch" ;;
esac
common="-std=c++20 -O3 -g1 -DNDEBUG -ffp-contract=off -Isrc/core/shim_include -Ibuild/acm/deps/include -ffunction-sections -fdata-sections"
rules=$root/rules-$mode.mk
units='src/machine/model2a src/core/mb86233_daytona_aot third_party/mame/i960/i960 src/core/i960_device src/rec/i960_rec src/machine/model2_video src/gpu/gpu3d_gles2'
mkdir -p "$(dirname "$rules")"
: > "$rules"
for unit in $units; do
    printf '%s: override CXXFLAGS += %s -fprofile-prefix-path=%s/%s\n' "$obj/$unit.o" "$special" "$PWD" "$obj" >> "$rules"
    printf '%s: %s\n' "$obj/$unit.o" "$rules" >> "$rules"
done
make -j7 -f Makefile -f "$rules" MODEL2_ORIGINAL=1 OBJ="$obj" BIN="$bin" \
    CXX='arm-linux-gnueabihf-g++ -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard' CXXFLAGS="$common" \
    LDLIBS='build/acm/deps/lib/libz.a -static-libstdc++ -static-libgcc -pthread -latomic -lgcov -Wl,--gc-sections -Wl,-rpath-link,/usr/arm-linux-gnueabihf/lib' \
    ACM_LIBS='build/acm/stock/libMali.so build/acm/stock/libasound.so.2' GPU3D=none \
    DAYTONA_TGP_GEN="${DAYTONA_TGP_GEN:-build/daytona/gen}" "$bin/daytona-acm-tgp"
arm-linux-gnueabihf-nm -nC "$bin/daytona-acm-tgp" > "$root/daytona-pgo-$mode.symbols.txt"
cp "$bin/daytona-acm-tgp" "$root/daytona-pgo-$mode-symbols"
arm-linux-gnueabihf-strip -o "$root/daytona-pgo-$mode-acm" "$bin/daytona-acm-tgp"
