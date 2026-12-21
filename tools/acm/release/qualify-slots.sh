#!/bin/sh
set -eu
. /tmp/save-ui-arm-a/recipes/arm-a-env.sh
cd /tmp/acm-save-ui
root=/tmp/save-ui-arm-a/slot-qualification
runtime=/work/vf2-recomp/build/acm/runtime
stock=/tmp/r337-n31/dry/nand-root/usr/lib
mkdir -p "$root"
sed '/^void glReadPixels() {}/d' tools/acm/check-daytona-evdev.c >"$root/evdev.c"
cat >>"$root/evdev.c" <<'EOS'
unsigned eglSwapBuffers(ptr d,ptr s){return 1;}
void glReadPixels(int x,int y,int w,int h,unsigned format,unsigned type,void *out){
    unsigned char *pixels=out;
    for(int j=0;j<h;++j)for(int i=0;i<w;++i){
        *pixels++=i%256; *pixels++=j%256; *pixels++=128; *pixels++=255;
    }
}
EOS
arm-linux-gnueabihf-gcc -O2 -shared -fPIC -o "$root/evdev.so" "$root/evdev.c" -ldl
cat >"$root/pause.events" <<'EOS'
30 59 1
30 60 1
31 59 0
31 60 0
32 108 1
33 108 0
34 30 1
35 30 0
36 30 1
37 30 0
38 48 1
39 48 0
40 48 1
41 48 0
EOS
: >"$root/empty.events"

play() {
    exe=$1 rom=$2; shift 2
    qemu-arm-static -cpu cortex-a7 -E LD_PRELOAD="$root/evdev.so" "$runtime/ld-linux-armhf.so.3" \
        --library-path "$runtime:$stock:/tmp/r337-n31/dry/nand-root/lib" \
        "$exe" "$rom" --uncapped --no-sound-board --detached-audio muted "$@"
}

case "$1" in
    daytona) exe=/tmp/save-ui-release/candidate-daytona/daytona-acm; rom=/tmp/vf2-r287-daytona.zip; export DAYTONA_STOCK_OVERLAY=1 ;;
    vf2) exe=/tmp/save-ui-arm-a/build/vf2-acm; rom=/work/vf2-recomp/roms/vf2.zip; export VF2_STOCK_HOST=1 ;;
esac

save=$(mktemp -d "$root/$1.XXXXXX")
echo "$save"
export ACM_STICK_CONTROLS=1 VF2_CHECK_WARMUP=0 VF2_PIPELINE_RENDER=1
PANEL_EVENTS="$root/pause.events" ACM_PAUSE_MENU=1 ACM_PAUSE_SAVEDIR="$save" \
    play "$exe" "$rom" --frames 160 --nvram "$save/pause.nv" >"$save/pause.log" 2>&1
test -s "$save/0000.png"
test -s "$save/0000.bin"
grep 'ACM_PAUSE' "$save/pause.log"
PANEL_EVENTS="$root/empty.events" play "$exe" "$rom" --frames 160 \
    --nvram "$save/resume.nv" --resume-slot "$save/0000.bin" >"$save/resume.log" 2>&1
grep 'state hash:' "$save/pause.log" >"$save/pause.hash"
grep 'state hash:' "$save/resume.log" >"$save/resume.hash"
cmp "$save/pause.hash" "$save/resume.hash"
cat "$save/resume.hash"
