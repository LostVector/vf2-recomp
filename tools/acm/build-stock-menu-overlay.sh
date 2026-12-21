#!/bin/sh
# Repackage the verified stock-overlay bridge into a fresh PC directory.
set -eu
[ "$#" -eq 4 ] || {
    echo "usage: $0 BASE_STICK USB_BOOT_SOURCE RELEASE_INPUTS OUTPUT" >&2
    exit 2
}
base=$1
src=$2
inputs=$3
out=$4
[ ! -e "$out" ] || { echo "output already exists: $out" >&2; exit 2; }
mkdir -p "$out/boot" "$out/roms" "$out/vf2/runtime" "$out/vf2/stock"
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
unsquashfs -no-progress -d "$stage/root" "$base/boot/batocera"
rt=$out/vf2/runtime
install -m 0755 "$src/init" "$stage/root/sbin/init"
for lib in "$base"/vf2/runtime/ld-linux-armhf.so.3 "$base"/vf2/runtime/lib*.so*; do
    cp -L "$lib" "$rt/"
done
for name in vf2-acm daytona-acm clock-watch lcd-guardian mbus-guardian lcd-pace.so sim-affinity.so; do
    install -m 0755 "$inputs/$name" "$rt/$name"
done
for name in atlas-bank.txt daytona.env env.sh profile.sh asound.conf; do
    install -m 0644 "$inputs/$name" "$rt/$name"
done
for name in vf2-supervisor run-overlay-game overlay-games.sh; do
    install -m 0755 "$src/$name" "$rt/$name"
done
cc=${CC:-arm-linux-gnueabihf-gcc}
"$cc" -static -O2 "$src/compose-icon.c" -I "$src/../../../third_party/stb" -lm -o "$stage/root/opt/vf2/compose-icon"
"$cc" -static -O2 "$src/mqreset.c" -lrt -o "$rt/vf2-mqreset"
"$cc" -static -O2 "$src/evlog.c" -o "$rt/evlog"
install -m 0755 "$stage/root/opt/vf2/compose-icon" "$rt/compose-icon"
cp -R "$src/stock/images" "$src/stock/hooks" "$out/vf2/stock/"
install -m 0755 "$src/stock/astro" "$out/vf2/stock/astro"
for file in "$src/init" "$rt/run-overlay-game" "$rt/vf2-supervisor" "$rt/overlay-games.sh" "$out/vf2/stock/astro"; do
    sh -n "$file"
done
mksquashfs "$stage/root" "$out/boot/batocera" -noappend -comp xz -all-root -processors 2 -no-progress
unsquashfs -cat "$out/boot/batocera" sbin/init | cmp "$src/init" -
cat >"$out/README.txt" <<'EOF'
Astro City Mini stock-menu overlay

Copy the boot, vf2 and roms folders to the root of the existing ACM-CFW
stick. Supply your own roms/vf2.zip and roms/daytona.zip. Boot with the
stick and select VIRTUA FIGHTER 2 or DAYTONA USA at the end of the list.
Hold Start + Coin (F1 + F2) for two seconds to return to the menu.
Daytona cabinet settings live in RAM for this boot. The ROMs stay
read-only. Boot without the stick to use the original factory menu.
EOF
printf '%s\n' 'Supply vf2.zip and daytona.zip here.' >"$out/roms/PUT-ROM-ZIPS-HERE.txt"
