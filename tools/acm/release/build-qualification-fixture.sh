#!/bin/sh
set -eu
recipe=$(cd "$(dirname "$0")" && pwd)
test "$#" = 2 || { echo "Usage: $0 <source-tree> <output-directory>" >&2; exit 2; }
mkdir -p "$2"
sed -e '/^void glReadPixels() {}/d' -e 's/name==0x1f03?""/name==0x1f03?"GL_OES_EGL_sync GL_EXT_multisampled_render_to_texture"/' \
    "$1/tools/acm/check-daytona-evdev.c" >"$2/fixture.c"
arm-linux-gnueabihf-gcc -O2 -shared -fPIC -o "$2/evdev.so" "$2/fixture.c" "$recipe/fixture-fence.c" -ldl
