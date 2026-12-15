#!/bin/sh
# Build the ARM hard-float helper programs into a separate staging directory.
set -eu
output=${1:?Specify an output directory}
mkdir -p "$output"
output=$(cd "$output" && pwd)
cd "$(dirname "$0")"
cc=${CC:-arm-linux-gnueabihf-gcc}
cxx=${CXX:-arm-linux-gnueabihf-g++}
for tool in clock-watch lcd-guardian mbus-guardian; do
    "$cc" -static -O2 -Wall -Wextra -Werror "$tool.c" -o "$output/$tool"
done
"$cc" -shared -fPIC -O2 -Wall -Wextra -Werror lcd-pace.c -o "$output/lcd-pace.so" -ldl -pthread
"$cxx" -shared -fPIC -O2 -Wall -Wextra -Werror sim-affinity.cpp -o "$output/sim-affinity.so" -ldl -pthread
cp run-vf2 profile.sh "$output/"
chmod +x "$output/run-vf2"
