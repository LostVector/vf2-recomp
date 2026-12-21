#!/bin/sh
set -eu
test "$#" = 2 || { echo "Usage: $0 <archived-source-tree> <output-directory>" >&2; exit 2; }
mkdir -p "$2"
out=$(cd "$2" && pwd)
cd "$1"
# The archive's source path is embedded in DWARF and contributes to the GNU build ID.
test "$(pwd -P)" = /tmp/vf2-r287-src
for h in gpu2d gpu3d; do cp "src/gpu/$h.h" "/tmp/postswap-save-$h.h"; cp "/tmp/r333-$h.h" "src/gpu/$h.h"; done
cp src/machine/parallel.h /tmp/postswap-parallel.original
cp /tmp/vf2-wake-parallel.h src/machine/parallel.h
cp src/host/egl_context.h /tmp/postswap-egl_context.original
cp /tmp/r335-egl_context.h src/host/egl_context.h
cp src/host/arm_cpu_samples.h /tmp/postswap-samples.original
cp /tmp/arm-sim-profile.h src/host/arm_cpu_samples.h
trap 'cp /tmp/postswap-parallel.original src/machine/parallel.h; cp /tmp/postswap-samples.original src/host/arm_cpu_samples.h; cp /tmp/postswap-egl_context.original src/host/egl_context.h; for h in gpu2d gpu3d; do cp "/tmp/postswap-save-$h.h" "src/gpu/$h.h"; done' EXIT
arm-linux-gnueabihf-g++ -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -std=c++20 -O3 -g1 -DNDEBUG -ffp-contract=off -Isrc/core/shim_include -Ibuild/acm/deps/include -I/tmp/r327-zstd/arm/usr/include -ffunction-sections -fdata-sections -DVF2_SCSP_ACCEL -Ibuild/gen -c src/host/acm-xrun-forward.cpp -o /tmp/acm-xrun-forward.o
arm-linux-gnueabihf-g++ -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -std=c++20 -O3 -g1 -DNDEBUG -ffp-contract=off -Isrc/core/shim_include -Ibuild/acm/deps/include -I/tmp/r327-zstd/arm/usr/include -ffunction-sections -fdata-sections -DVF2_SCSP_ACCEL -Ibuild/gen -c src/gpu/gpu2d-client-vertices.cpp -o /tmp/gpu2d-client-vertices.o
model=/tmp/r337-model-pgo/obj/src/machine/model2a.o
gpu=/tmp/r337-packet-pgo/generate/src/gpu/gpu3d_gles2.o
obj=build/acm/r287-obj-use
sed -e "s@$obj/src/gpu/gpu2d_gles2.o@/tmp/gpu2d-client-vertices.o@" -e "s@/tmp/r327-arm/model2a.o@$model@" -e "s@$obj/src/gpu/gpu3d_gles2.o@$gpu@" -e 's@/tmp/r327-arm/acm_main.o@/tmp/acm-xrun-forward.o@' -e 's@/tmp/r327-arm/vf2-acm@/tmp/vf2-xrun-forward@' -e 's@$@ -Wl,--export-dynamic-symbol=pthread_create -Wl,-Map,/tmp/vf2-xrun-forward.map@' /tmp/r327-arm/link.sh | sh
sh /tmp/verify-profile-link.sh /tmp/vf2-xrun-forward.map "$model" "$gpu" "$obj/src/rec/i960_native.o" "$obj/third_party/mame/m68000/m68000.o" "$obj/third_party/mame/m68000/m68000-sdp.o"
arm-linux-gnueabihf-strip --strip-all -o /tmp/vf2-xrun-forward-release /tmp/vf2-xrun-forward
expected=f9a106ecf1f59e9f94de8289206017ae2ed01e99a111cdb724d1e562f397093f
printf '%s  %s\n' "$expected" /tmp/vf2-xrun-forward-release | sha256sum --check
cp /tmp/vf2-xrun-forward-release "$out/vf2-acm"
