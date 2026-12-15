#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
mode=${1:?Expected generate or use}
case "$mode" in generate|use) ;; *) exit 2 ;; esac

obj=build/acm/vf2-candidate-obj-$mode
bin=build/acm/vf2-candidate-$mode/bin
profiles=${VF2_PROFILE_INPUT:-build/acm/vf2-candidate-profiles}
if [ "$mode" = use ]; then profiles=$(cd "$profiles" && pwd); fi
device_profile=${VF2_PROFILE_OUTPUT:-/run/vf2/pgo}
rules=build/acm/vf2-candidate-$mode.mk
mkdir -p build/acm

flags='-std=c++20 -O3 -g1 -DNDEBUG -ffp-contract=off -Isrc/core/shim_include -Ibuild/acm/deps/include -ffunction-sections -fdata-sections -DVF2_SCSP_ACCEL'
links='build/acm/deps/lib/libz.a -static-libstdc++ -static-libgcc -pthread -latomic -Wl,--gc-sections -Wl,-rpath-link,/usr/arm-linux-gnueabihf/lib'
if [ "$mode" = generate ]; then links="$links -lgcov"; fi
for unit in src/machine/model2a src/rec/i960_native third_party/mame/m68000/m68000 \
            third_party/mame/m68000/m68000-sdf third_party/mame/m68000/m68000-sdp; do
    if [ "$mode" = use ]; then
        sample="$profiles/$(printf '%s' "$unit" | tr / '#').gcda"
        test -s "$sample" || { echo "Missing training profile $sample" >&2; exit 2; }
        profile_flags="-fprofile-use=$profiles -fprofile-correction -fprofile-partial-training -Wmissing-profile -Werror=coverage-mismatch"
    else
        profile_flags="-fprofile-generate=$device_profile -fprofile-update=atomic"
    fi
    printf '%s: override CXXFLAGS += -fprofile-prefix-path=%s/%s %s\n' \
        "$obj/$unit.o" "$PWD" "$obj" "$profile_flags"
done > "$rules"

make -j"${JOBS:-6}" -f Makefile -f "$rules" OBJ="$obj" BIN="$bin" VF2_SCSP_ACCEL=1 \
    CXX='arm-linux-gnueabihf-g++ -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard' \
    CXXFLAGS="$flags" LDLIBS="$links" \
    ACM_LIBS='build/acm/stock/libMali.so build/acm/stock/libasound.so.2' \
    GPU3D=none "$bin/vf2-acm-tgp"
arm-linux-gnueabihf-strip -o "$bin/vf2" "$bin/vf2-acm-tgp"
sha256sum "$bin/vf2" > "$bin/vf2.sha256"
cat "$bin/vf2.sha256"
