#!/bin/sh
# Build the standalone VF2 USB boot payload.
#
# This script runs inside the ARM build container (it needs mksquashfs,
# mkfs.vfat, mtools and qemu-arm for the offline checks). It produces:
#
#   OUT/boot/batocera        squashfs root filesystem
#   OUT/usb-stick/           tree to copy onto a FAT32 stick
#   OUT/vf2-usb-boot.img     partitioned FAT32 disk image (layout check)
#   OUT/manifest.sha256      checksums
#
# The squashfs contains only our frontend, a busybox, and the glibc runtime.
# libMali/libasound/mali.ko are read from the console's own stock rootfs at
# boot, so they are not redistributed here.
set -eu

usage() {
    cat <<'EOF'
usage: build-usb-boot.sh --binary FILE --busybox FILE --runtime DIR \
       --stocklibs DIR --src DIR --out DIR --kernel-config FILE \
       [--fat-mb N] [--label NAME]

  --binary         archived known-good vf2-acm frontend
  --busybox        dynamically linked stock busybox (needs the runtime libs)
  --runtime        glibc 2.36 runtime directory (ld-linux, libc, libm, ...)
  --stocklibs      directory with stock libMali.so and libasound.so.2 (verify only)
  --src            directory with init, run-vf2.sh, env.sh, asound.conf
  --out            output directory (created if missing)
  --kernel-config  kernel .config extracted from the ACM-CFW uImage; the build
                   fails unless it enables every feature the payload needs,
                   including the squashfs compressor
EOF
}

binary= busybox= runtime= stocklibs= src= out= fat_mb=64 label=VF2USB kernel_config=
while [ $# -gt 0 ]; do
    case "$1" in
        --binary) binary=$2; shift 2 ;;
        --busybox) busybox=$2; shift 2 ;;
        --runtime) runtime=$2; shift 2 ;;
        --stocklibs) stocklibs=$2; shift 2 ;;
        --src) src=$2; shift 2 ;;
        --out) out=$2; shift 2 ;;
        --kernel-config) kernel_config=$2; shift 2 ;;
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
for f in init run-vf2.sh env.sh asound.conf evlog.c; do
    [ -f "$src/$f" ] || { echo "missing $src/$f" >&2; exit 2; }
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
         "$stage"/overlay "$stage"/stock "$stage"/opt/vf2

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
         opt/vf2/vf2-acm opt/vf2/evlog opt/vf2/run-vf2.sh \
         opt/vf2/env.sh opt/vf2/asound.conf; do
    unsquashfs -ll "$sq" "$f" >/dev/null 2>&1 || { echo "missing $f" >&2; exit 1; }
done

echo "== checking init and launcher syntax"
unsquashfs -cat "$sq" sbin/init | sh -n
unsquashfs -cat "$sq" opt/vf2/run-vf2.sh | sh -n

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

echo "== building FAT32 image"
tree="$out/usb-stick"
rm -rf "$tree"
mkdir -p "$tree/boot" "$tree/roms"
cp "$sq" "$tree/boot/batocera"
cat >"$tree/roms/PUT-VF2-ZIP-HERE.txt" <<'EOF'
Copy the VF2 Version 2.1 ROM here as vf2.zip.
The boot init reads /boot/roms/vf2.zip (the FAT root's roms/ directory).
The ROM stays on the stick; it is never modified.
EOF
cat >"$tree/README.txt" <<'EOF'
VF2 standalone USB boot

Format one USB stick as a single FAT32 partition, then copy the boot/ and
roms/ directories from this tree to the root of that partition. Put the
VF2 Version 2.1 vf2.zip in roms/.

Boot with the stick inserted to run VF2. Power on without the stick to get
the factory menu.
EOF

# Build a real disk image with one FAT32 partition at LBA 2048 (1 MiB), so
# the kernel exposes it as /dev/sda1 exactly like the boot flow expects.
img="$out/vf2-usb-boot.img"
part_start=2048
part_bytes=$((fat_mb * 1024 * 1024 - part_start * 512))
fat="$out/.partition.fat"
rm -f "$img" "$fat"
# Fixed timestamps and volume id keep the image reproducible as well.
touch -t 198001010000.00 "$tree/boot/batocera" \
    "$tree/roms/PUT-VF2-ZIP-HERE.txt" "$tree/README.txt"
dd if=/dev/zero of="$fat" bs=1 count=0 seek="$part_bytes" status=none
mkfs.vfat -F 32 -n "$label" -h "$part_start" -i 56463255 "$fat" >/dev/null
mmd -i "$fat" ::/boot
mcopy -m -i "$fat" "$sq" ::/boot/batocera
mmd -i "$fat" ::/roms
mcopy -m -i "$fat" "$tree/roms/PUT-VF2-ZIP-HERE.txt" ::/roms/
mcopy -m -i "$fat" "$tree/README.txt" ::/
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
mcopy -i "$img@@1048576" ::/boot/batocera "$out/.roundtrip.batocera"
if cmp -s "$sq" "$out/.roundtrip.batocera"; then
    echo "   partition round-trip: ok"
else
    echo "   partition round-trip: MISMATCH" >&2
    rm -f "$fat" "$out/.roundtrip.batocera"
    exit 1
fi
rm -f "$fat" "$out/.roundtrip.batocera"

echo "== manifest"
(
    cd "$out"
    sha256sum boot/batocera vf2-usb-boot.img >manifest.sha256
)
cat "$out/manifest.sha256"

echo "== done"
