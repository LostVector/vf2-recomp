#!/bin/sh
# Run in the ARM build container. Do not run against a dirty checkout.
set -eu
test "$#" = 2 || { echo "usage: $0 <source-tree> <output-directory>" >&2; exit 2; }
tree=$(cd "$1" && pwd)
mkdir -p "$2"
out=$(cd "$2" && pwd)
archive=${DAYTONA_RELEASE_ARCHIVE:-/tmp/r325b}
zstd=${ACM_ZSTD_ROOT:-/tmp/r327-zstd/arm/usr}
if [ ! -e "$tree/src/host/acm_pause_screen.h" ]; then
    sh "$archive/relink.sh" "$tree" "$out/daytona-unstripped"
    arm-linux-gnueabihf-strip --strip-all -o "$out/daytona-acm" "$out/daytona-unstripped"
    printf '%s  %s\n' 'e7cfad4b02aa8931f49e8614d49f326256c0824d6dff0c8d82e37b3f1890e0f1' "$out/daytona-acm" | sha256sum --check
else
    # fec47a3 needs the checkpoint symbols and the new virtual GPU interface.
    # Keep the archived compiled TGP object. Rebuild C++ against this tree.
    cd "$tree"
    obj="$out/arm-obj"
    aot="$obj/src/core/mb86233_daytona_aot.o"
    old=${DAYTONA_R325_OBJECTS:-/tmp/r299-build/build/daytona/arm-obj}
    gen=${DAYTONA_TGP_GEN:-/work/daytona-ship-main-build/build/daytona/gen}
    deps=${ACM_ARM_INPUTS:-/tmp/vf2-integrated-audio/build/acm}
    for file in src/core/mb86233.cpp src/core/mb86233.h src/core/mb86233_aot.cpp         src/core/mame_shim.h src/core/tgp_sample_context.h; do
        a=$(tr -d '\015' <"$tree/$file" | sha256sum)
        b=$(tr -d '\015' <"$archive/committed-tree/$file" | sha256sum)
        test "$a" = "$b" || { echo "TGP input differs: $file" >&2; exit 2; }
    done
    mkdir -p "$(dirname "$aot")" "$out/raw"
    cp "$old/src/core/mb86233_daytona_aot.o" "$aot"
    make -j"${JOBS:-8}" -o "$aot" MODEL2_ORIGINAL=1 OBJ="$obj" BIN="$out/raw"         CXX='arm-linux-gnueabihf-g++ -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard'         CXXFLAGS="-std=c++20 -O3 -DNDEBUG -ffp-contract=off -Isrc/core/shim_include -I$deps/deps/include -I$zstd/include -ffunction-sections -fdata-sections"         LDLIBS="$deps/deps/lib/libz.a -static-libstdc++ -static-libgcc -pthread -latomic -Wl,--gc-sections -Wl,-Map,$out/daytona.map"         ACM_LIBS="$deps/stock/libMali.so $deps/stock/libasound.so.2"         ACM_CHECKPOINT_LIBS="$zstd/lib/arm-linux-gnueabihf/libzstd.a"         DAYTONA_TGP_GEN="$gen" GPU3D=none "$out/raw/daytona-acm-tgp"
    grep -F "$aot" "$out/daytona.map" >/dev/null
    arm-linux-gnueabihf-strip --strip-all -o "$out/daytona-acm" "$out/raw/daytona-acm-tgp"
fi
sha256sum "$out/daytona-acm"
