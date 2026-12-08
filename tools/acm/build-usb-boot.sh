#!/bin/sh
# Build the VF2 USB boot payload.
#
# The squashfs init has two modes:
#
#   stock       (default) overlays the pristine NAND root, installs the VF2
#               entry into the stock launcher, and runs the stock /sbin/init.
#               The dispatcher, ID 50 art, title generator, and frontend
#               runtime are read from the FAT side (vf2/).
#   standalone  (boot/vf2-standalone or no stock payload) runs VF2 directly.
#
# This script runs inside the ARM build container (it needs mksquashfs,
# mkfs.vfat, mtools and qemu-arm for the offline checks). It produces:
#
#   OUT/boot/batocera        squashfs root filesystem
#   OUT/usb-stick/           tree to copy onto a FAT32 stick
#   OUT/vf2-usb-boot.img     partitioned FAT32 disk image (layout check)
#   OUT/manifest.sha256      checksums
#
# The squashfs contains our init, a busybox, the glibc runtime, the frontend,
# and the small static helpers (evlog, switchroot, compose-icon). The boot
# payload on the FAT side carries the supervisor, the dispatcher, the ID 50 art
# and the runtime copy that the overlay installs into the stock root.
# libMali/libasound/mali.ko are read from the console's own stock rootfs at
# boot, so they are not redistributed here.
set -eu

usage() {
    cat <<'EOF'
usage: build-usb-boot.sh --binary FILE --busybox FILE --runtime DIR \
       --stocklibs DIR --src DIR --out DIR --kernel-config FILE \
       [--stb DIR] [--fat-mb N] [--label NAME]

  --binary         archived known-good vf2-acm frontend (stock-menu build)
  --busybox        dynamically linked stock busybox (needs the runtime libs)
  --runtime        glibc 2.36 runtime directory (ld-linux, libc, libm, ...)
  --stocklibs      directory with stock libMali.so and libasound.so.2 (verify only)
  --src            directory with init, run-vf2.sh, env.sh, asound.conf
  --out            output directory (created if missing)
  --kernel-config  kernel .config extracted from the ACM-CFW uImage; the build
                   fails unless it enables every feature the payload needs,
                   including the squashfs compressor
  --stb            directory with stb_image.h (default: repo third_party/stb);
                   only needed to build the boot-time icon composer
EOF
}

binary= busybox= runtime= stocklibs= src= out= fat_mb=64 label=VF2USB kernel_config= stb=
while [ $# -gt 0 ]; do
    case "$1" in
        --binary) binary=$2; shift 2 ;;
        --busybox) busybox=$2; shift 2 ;;
        --runtime) runtime=$2; shift 2 ;;
        --stocklibs) stocklibs=$2; shift 2 ;;
        --src) src=$2; shift 2 ;;
        --out) out=$2; shift 2 ;;
        --kernel-config) kernel_config=$2; shift 2 ;;
        --stb) stb=$2; shift 2 ;;
        --fat-mb) fat_mb=$2; shift 2 ;;
        --label) label=$2; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

for v in binary busybox runtime stocklibs src out kernel_config; do
    eval "value=\$$v"
    [ -n "$value" ] || { echo "missing --$v" >&2; exit 2; }
done
for f in "$binary" "$busybox" "$kernel_config"; do
    [ -f "$f" ] || { echo "not a file: $f" >&2; exit 2; }
done
for d in "$runtime" "$stocklibs" "$src"; do
    [ -d "$d" ] || { echo "not a directory: $d" >&2; exit 2; }
done
for f in init run-vf2.sh env.sh asound.conf evlog.c compose-icon.c mqreset.c switchroot.c \
         vf2-supervisor stock/astro \
         stock/hooks/S94vf2diag stock/hooks/S99vf2diag \
         stock/hooks/gameapp stock/hooks/shutdown-detection; do
    [ -f "$src/$f" ] || { echo "missing $src/$f" >&2; exit 2; }
done
if [ -z "$stb" ]; then
    root=$(dirname "$0")/../../..
    if [ -f "$root/third_party/stb/stb_image.h" ]; then
        stb=$root/third_party/stb
    fi
fi
if [ -z "$stb" ] || [ ! -f "$stb/stb_image.h" ]; then
    echo "missing stb_image.h; pass --stb DIR" >&2
    exit 2
fi
for d in "$src/stock/images"; do
    [ -d "$d" ] || { echo "missing $d" >&2; exit 2; }
done
command -v arm-linux-gnueabihf-gcc >/dev/null || {
    echo "arm-linux-gnueabihf-gcc not found" >&2
    exit 1
}

# The ACM-CFW kernel has no squashfs zlib support; gzip images fail to mount.
# Fail the build rather than produce an image the console cannot read.
squash_comp=xz
squash_comp_cfg=CONFIG_SQUASHFS_XZ
require_cfg() {
    grep -q "^CONFIG_$1=y" "$kernel_config" || {
        echo "kernel config $kernel_config lacks CONFIG_$1=y" >&2
        exit 1
    }
}
reject_cfg() {
    if grep -q "^CONFIG_$1=y" "$kernel_config"; then
        echo "kernel config $kernel_config enables CONFIG_$1, which this payload must not use" >&2
        exit 1
    fi
}
echo "== checking kernel features in $kernel_config"
require_cfg SQUASHFS
require_cfg "${squash_comp_cfg#CONFIG_}"
require_cfg DEVTMPFS
require_cfg DEVTMPFS_MOUNT
require_cfg TMPFS
require_cfg EXT4_FS
require_cfg FAT_FS
require_cfg VFAT_FS
require_cfg NLS_CODEPAGE_437
require_cfg NLS_ISO8859_1
require_cfg BLK_DEV_LOOP
require_cfg OVERLAYFS_FS
require_cfg MODULES
reject_cfg MODVERSIONS
require_cfg BLK_SUNXI_NAND
require_cfg FB_SUNXI
require_cfg INPUT_EVDEV
require_cfg SND
require_cfg SND_SOC
require_cfg SND_SUNXI_SOC_AUDIOCODEC
require_cfg PROC_FS
require_cfg SYSFS
echo "   required features present; squashfs compressor $squash_comp"

mkdir -p "$out"
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT

echo "== staging squashfs root"
mkdir -p "$stage"/bin "$stage"/sbin "$stage"/lib "$stage"/usr/lib \
         "$stage"/etc "$stage"/proc "$stage"/sys "$stage"/dev \
         "$stage"/tmp "$stage"/run "$stage"/var/log "$stage"/boot \
         "$stage"/overlay "$stage"/stock "$stage"/nandd "$stage"/newroot \
         "$stage"/opt/vf2

install -m 0755 "$busybox" "$stage/bin/busybox"
ln -s busybox "$stage/bin/sh"

for lib in "$runtime"/*; do
    [ -f "$lib" ] || continue
    install -m 0755 "$lib" "$stage/lib/$(basename "$lib")"
done

install -m 0755 "$binary" "$stage/opt/vf2/vf2-acm"
install -m 0644 "$src/env.sh" "$stage/opt/vf2/env.sh"
install -m 0644 "$src/asound.conf" "$stage/opt/vf2/asound.conf"
install -m 0755 "$src/run-vf2.sh" "$stage/opt/vf2/run-vf2.sh"
install -m 0755 "$src/init" "$stage/sbin/init"

echo "== building evlog"
arm-linux-gnueabihf-gcc -O2 -static -mcpu=cortex-a7 \
    "$src/evlog.c" -o "$stage/opt/vf2/evlog"
file "$stage/opt/vf2/evlog" | sed 's/^/   /'
if arm-linux-gnueabihf-readelf -l "$stage/opt/vf2/evlog" | grep -q INTERP; then
    echo "evlog is not static" >&2
    exit 1
fi

echo "== building switchroot"
arm-linux-gnueabihf-gcc -O2 -static -mcpu=cortex-a7 \
    "$src/switchroot.c" -o "$stage/opt/vf2/switchroot"
file "$stage/opt/vf2/switchroot" | sed 's/^/   /'
if arm-linux-gnueabihf-readelf -l "$stage/opt/vf2/switchroot" | grep -q INTERP; then
    echo "switchroot is not static" >&2
    exit 1
fi

echo "== building compose-icon"
arm-linux-gnueabihf-gcc -O2 -static -mcpu=cortex-a7 -I"$stb" \
    "$src/compose-icon.c" -o "$stage/opt/vf2/compose-icon"
file "$stage/opt/vf2/compose-icon" | sed 's/^/   /'
if arm-linux-gnueabihf-readelf -l "$stage/opt/vf2/compose-icon" | grep -q INTERP; then
    echo "compose-icon is not static" >&2
    exit 1
fi

echo "== building vf2-mqreset"
arm-linux-gnueabihf-gcc -O2 -static -mcpu=cortex-a7 "$src/mqreset.c" -o "$stage/opt/vf2/vf2-mqreset"
file "$stage/opt/vf2/vf2-mqreset" | sed 's/^/   /'
if arm-linux-gnueabihf-readelf -l "$stage/opt/vf2/vf2-mqreset" | grep -q INTERP; then
    echo "vf2-mqreset is not static" >&2
    exit 1
fi

echo "== writing squashfs"
sq="$out/boot/batocera"
mkdir -p "$out/boot"
rm -f "$sq"
# This kernel is built with CONFIG_SQUASHFS_XZ=y and CONFIG_SQUASHFS_ZLIB is
# unset, so the image must be xz-compressed; a gzip image would fail to mount
# and drop the ACM-CFW init to a shell. Fixed timestamps keep it reproducible.
mksquashfs "$stage" "$sq" -noappend -all-root -no-xattrs -comp "$squash_comp" \
    -mkfs-time 0 -all-time 0 -no-progress >/dev/null
echo "   $sq ($(stat -c %s "$sq") bytes)"
got_comp=$(unsquashfs -s "$sq" | awk '/^Compression /{print $2}')
[ "$got_comp" = "$squash_comp" ] || {
    echo "squashfs compressor is $got_comp, expected $squash_comp" >&2
    exit 1
}
echo "   compressor $got_comp"

echo "== checking squashfs contents"
unsquashfs -ll "$sq" >/dev/null
for f in sbin/init bin/busybox bin/sh lib/ld-linux-armhf.so.3 \
         opt/vf2/vf2-acm opt/vf2/evlog opt/vf2/compose-icon \
         opt/vf2/vf2-mqreset \
         opt/vf2/switchroot \
         opt/vf2/run-vf2.sh opt/vf2/env.sh opt/vf2/asound.conf; do
    unsquashfs -ll "$sq" "$f" >/dev/null 2>&1 || { echo "missing $f" >&2; exit 1; }
done

echo "== checking init and launcher syntax"
unsquashfs -cat "$sq" sbin/init | sh -n
unsquashfs -cat "$sq" opt/vf2/run-vf2.sh | sh -n
sh -n "$src/stock/astro"
sh -n "$src/vf2-supervisor"
sh -n "$src/stock/hooks/gameapp"
sh -n "$src/stock/hooks/S94vf2diag"
sh -n "$src/stock/hooks/S99vf2diag"
sh -n "$src/stock/hooks/shutdown-detection"
if command -v shellcheck >/dev/null; then
    shellcheck -s sh -S error "$src/init" "$src/stock/astro" "$src/run-vf2.sh" \
        "$src/vf2-supervisor" "$src/stock/hooks/gameapp" \
        "$src/stock/hooks/S94vf2diag" "$src/stock/hooks/S99vf2diag" \
        "$src/stock/hooks/shutdown-detection"
fi

echo "== checking binary checksum"
got=$(unsquashfs -cat "$sq" opt/vf2/vf2-acm | sha256sum | cut -d' ' -f1)
want=$(sha256sum "$binary" | cut -d' ' -f1)
[ "$got" = "$want" ] || { echo "binary checksum mismatch" >&2; exit 1; }
echo "   sha256 $got"

echo "== checking dynamic libraries resolve"
qemu=$(command -v qemu-arm-static || command -v qemu-arm || true)
[ -n "$qemu" ] || { echo "qemu-arm not found" >&2; exit 1; }
"$qemu" "$stage/lib/ld-linux-armhf.so.3" \
    --library-path "$stage/lib:$stocklibs" --list "$stage/opt/vf2/vf2-acm" \
    >"$out/vf2-acm.libs.txt"
if grep -q 'not found' "$out/vf2-acm.libs.txt"; then
    grep 'not found' "$out/vf2-acm.libs.txt" >&2
    echo "unresolved libraries" >&2
    exit 1
fi
echo "   $(wc -l <"$out/vf2-acm.libs.txt") libraries resolved"

echo "== checking payload busybox runs"
"$qemu" -L "$stage" "$stage/bin/busybox" echo ok >/dev/null

# The squashfs has no applet symlinks, so the init may only call busybox
# through $BB. Fail the build if the init names an applet this busybox lacks.
echo "== checking init applets"
"$qemu" -L "$stage" "$stage/bin/busybox" --list >"$stage/applets.txt"
for a in $(grep -o '\$BB [a-zA-Z0-9_]*' "$src/init" | awk '{print $2}' | sort -u); do
    grep -qx "$a" "$stage/applets.txt" || {
        echo "init uses busybox applet '$a' but the payload busybox lacks it" >&2
        exit 1
    }
done
echo "   $(grep -c . "$stage/applets.txt") applets available"
rm -f "$stage/applets.txt"

echo "== checking stock-menu art"
png_ok=0
check_png() {
    file "$1" | grep -q "PNG image data, $2 x $3,.*RGBA" || {
        echo "unexpected image $1 (want $2x$3 RGBA)" >&2
        exit 1
    }
}
for f in $(find "$src/stock/images" -type f -name '*.png'); do
    file "$f" | grep -q "RGBA" || {
        echo "image $f is not RGBA" >&2
        exit 1
    }
done
for n in 1 2 3; do
    check_png "$src/stock/images/game_details_hi_050_$n.png" 414 306
    png_ok=$((png_ok + 1))
done
check_png "$src/stock/images/new_game_050.png" 362 282
png_ok=$((png_ok + 1))
for lang in 0 1 2 3; do
    check_png "$src/stock/images/lang/$lang/game_details_low_050.png" 558 196
    check_png "$src/stock/images/lang/$lang/game_overview_050.png" 499 272
    check_png "$src/stock/images/lang/$lang/title_50.png" 528 44
    check_png "$src/stock/images/lang/$lang/control_panel_050.png" 647 272
    png_ok=$((png_ok + 4))
done
[ "$png_ok" -eq 20 ] || { echo "expected 20 ID 50 images, found $png_ok" >&2; exit 1; }
echo "   20 placeholder images, sizes and RGBA match the stock slots"

echo "== building FAT32 image"
tree="$out/usb-stick"
rm -rf "$tree"
mkdir -p "$tree/boot" "$tree/roms" "$tree/vf2/stock" "$tree/vf2/runtime"
cp "$sq" "$tree/boot/batocera"

# Stock-menu payload: the dispatcher and the ID 50 art are read by the
# bridge init; the runtime is copied into the overlay's tmpfs upper at boot.
cp "$src/stock/astro" "$tree/vf2/stock/astro"
cp -R "$src/stock/images" "$tree/vf2/stock/images"
cp -R "$src/stock/hooks" "$tree/vf2/stock/hooks"
cp "$binary" "$tree/vf2/runtime/vf2-acm"
for lib in "$runtime"/*; do
    [ -f "$lib" ] || continue
    cp "$lib" "$tree/vf2/runtime/$(basename "$lib")"
done
cp "$src/env.sh" "$tree/vf2/runtime/env.sh"
cp "$src/asound.conf" "$tree/vf2/runtime/asound.conf"
cp "$src/vf2-supervisor" "$tree/vf2/runtime/vf2-supervisor"
cp "$stage/opt/vf2/evlog" "$tree/vf2/runtime/evlog"
cp "$stage/opt/vf2/compose-icon" "$tree/vf2/runtime/compose-icon"
cp "$stage/opt/vf2/vf2-mqreset" "$tree/vf2/runtime/vf2-mqreset"
for f in ld-linux-armhf.so.3 libc.so.6 vf2-acm env.sh asound.conf \
         vf2-supervisor evlog compose-icon vf2-mqreset; do
    [ -f "$tree/vf2/runtime/$f" ] || { echo "missing vf2/runtime/$f" >&2; exit 1; }
done
for f in astro hooks/gameapp hooks/shutdown-detection \
         hooks/S94vf2diag hooks/S99vf2diag; do
    [ -f "$tree/vf2/stock/$f" ] || { echo "missing vf2/stock/$f" >&2; exit 1; }
done

cat >"$tree/roms/PUT-VF2-ZIP-HERE.txt" <<'EOF'
Copy the VF2 Version 2.1 ROM here as vf2.zip.
The dispatcher reads /roms/vf2.zip from this stick.
The ROM stays on the stick; it is never modified.
EOF
cat >"$tree/README.txt" <<'EOF'
VF2 in the stock Aster City Mini menu

Copy the boot/, vf2/ and roms/ directories to the root of one FAT32 USB
stick with a single partition, then put the VF2 Version 2.1 ROM at
roms/vf2.zip.

Boot with the stick: it overlays the stock root with a read-only NAND
lower layer, so the factory menu is unchanged apart from VIRTUA FIGHTER 2
as the last entry, No. 38 (scroll down). Launching it runs VF2; holding
Start+Coin (F1+F2) for two seconds returns to the menu. While VF2 runs the
menu is stopped to make room (the stock menu is about 105 MB resident and
VF2 needs about 135 MB); the resident supervisor restarts it on exit, and
the power switch still shows the normal "shutting down" screen and powers
the console off.

The ID 50 artwork on the stick is placeholder text; the small genre badge
on the list row is composed at boot from the console's own title_01.png.
No cabinet or box art is included.

No NAND partition is written. vf2-boot.log on the stick records each
boot's mount steps. Boot without the stick for the untouched factory
menu.
EOF

# Build a real disk image with one FAT32 partition at LBA 2048 (1 MiB), so
# the kernel exposes it as /dev/sda1 exactly like the boot flow expects.
img="$out/vf2-usb-boot.img"
part_start=2048
part_bytes=$((fat_mb * 1024 * 1024 - part_start * 512))
fat="$out/.partition.fat"
rm -f "$img" "$fat"
# Fixed timestamps and volume id keep the image reproducible as well.
find "$tree" -exec touch -t 198001010000.00 {} +
dd if=/dev/zero of="$fat" bs=1 count=0 seek="$part_bytes" status=none
mkfs.vfat -F 32 --invariant -n "$label" -h "$part_start" -i 56463255 "$fat" >/dev/null
# Copy the whole tree in one -m (preserve mtime) pass, including directories.
# With mkfs.vfat --invariant and the fixed tree timestamps, repeated builds of
# the image are byte-identical.
mcopy -s -m -i "$fat" "$tree"/* ::/
fsck.vfat -n "$fat" >/dev/null

dd if=/dev/zero of="$img" bs=1M count="$fat_mb" status=none
sfdisk "$img" >/dev/null <<EOF
label: dos
label-id: 0x56463255
start=$part_start, type=c
EOF
dd if="$fat" of="$img" bs=512 seek="$part_start" conv=notrunc status=none

sfdisk -l "$img" | sed 's/^/   /'
mdir -i "$img@@1048576" ::/ | sed 's/^/   /'
mdir -i "$img@@1048576" ::/boot | sed 's/^/   /'
mdir -i "$img@@1048576" ::/vf2/stock | sed 's/^/   /'
mdir -i "$img@@1048576" ::/vf2/runtime | sed 's/^/   /'
mcopy -i "$img@@1048576" ::/boot/batocera "$out/.roundtrip.batocera"
if cmp -s "$sq" "$out/.roundtrip.batocera"; then
    echo "   partition round-trip: ok"
else
    echo "   partition round-trip: MISMATCH" >&2
    rm -f "$fat" "$out/.roundtrip.batocera"
    exit 1
fi
mcopy -i "$img@@1048576" ::/vf2/stock/astro "$out/.roundtrip.astro"
mcopy -i "$img@@1048576" ::/vf2/runtime/vf2-acm "$out/.roundtrip.vf2"
if cmp -s "$src/stock/astro" "$out/.roundtrip.astro" &&
   cmp -s "$binary" "$out/.roundtrip.vf2"; then
    echo "   stock payload round-trip: ok"
else
    echo "   stock payload round-trip: MISMATCH" >&2
    rm -f "$fat" "$out/.roundtrip.astro" "$out/.roundtrip.vf2"
    exit 1
fi
rm -f "$fat" "$out/.roundtrip.batocera" "$out/.roundtrip.astro" "$out/.roundtrip.vf2"

echo "== manifest"
(
    cd "$out"
    sha256sum boot/batocera vf2-usb-boot.img >manifest.sha256
)
(
    cd "$tree"
    find . -type f | sort | xargs sha256sum
) >"$out/usb-stick.sha256"
cat "$out/manifest.sha256"

echo "== done"
