#!/bin/sh
# Launch the archived known-good frontend from the squashfs payload.
# The ROM stays on the FAT partition; --release-rom is deliberately omitted.
set -u

home=/opt/vf2
export ALSA_CONFIG_PATH="$home/asound.conf"
. "$home/env.sh"
export HOME=/tmp
cd /tmp

exec /lib/ld-linux-armhf.so.3 \
    --library-path /lib:/stock/usr/lib:/stock/lib \
    "$home/vf2-acm" "${ROM:-/boot/roms/vf2.zip}" \
    --rotate 270 \
    --no-sound-board \
    --detached-audio speaker \
    --report-every 300 \
    --capture /run/vf2-capture.png \
    --capture-frames 300
