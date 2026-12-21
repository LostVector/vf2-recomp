#!/bin/sh
set -eu
test "$#" = 4 || { echo "Usage: $0 <archived-R1-NANDC-image> <Logo-A.png> <Inter.ttf> <output-directory>" >&2; exit 2; }
source=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$4"
out=$(cd "$4" && pwd)
python3 "$source/extract-strip.py" "$2" "$3" "$out/strip-data.h"
(
    cd "$source"
    arm-linux-gnueabihf-gcc -Os -marm -march=armv7ve -mfpu=neon-vfpv4 \
        -mtune=cortex-a7 -ffunction-sections -fdata-sections \
        -static -nostdlib -ffreestanding -Wl,--build-id=none -I"$out" bootstatus.c -o "$out/bootstatus"
    arm-linux-gnueabihf-gcc -Os -marm -march=armv7ve -mfpu=neon-vfpv4 -mtune=cortex-a7 \
        -static -nostdlib -ffreestanding -Wl,--build-id=none -s usb-poll-delay.c -o "$out/usb-poll-delay"
)
printf '%s  %s\n' f250dac14b7af5fabd67b13b50158d42b35958bc592b52800bfaa8127d23a5c4 \
    "$out/bootstatus" | sha256sum --check
python3 "$source/pack.py" "$1" "$out"
