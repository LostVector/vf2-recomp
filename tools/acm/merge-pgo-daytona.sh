#!/bin/sh
# Merge the per-course PGO training profiles into build/daytona/pgo/data,
# checking that every course produced the same set of .gcda files first.
set -eu
cd "$(dirname "$0")/../.."
d=build/daytona/pgo
srcs=''
for c in "$@"; do
    test -d "$d/training-$c" || { echo "missing $d/training-$c" >&2; exit 2; }
    srcs="$srcs $d/training-$c"
done
test -n "$srcs" || { echo 'usage: merge-pgo-daytona.sh COURSE [COURSE...]' >&2; exit 2; }
names() { find "$1" -maxdepth 1 -name '*.gcda' -printf '%f\n' | LC_ALL=C sort; }
first=$(echo $srcs | cut -d' ' -f1)
names "$first" > "$d/gcda-names.txt"
test "$(wc -l < "$d/gcda-names.txt")" -eq 7 || { echo 'expected 7 profile units' >&2; exit 2; }
for s in $srcs; do names "$s" | cmp "$d/gcda-names.txt" -; done
rm -rf "$d/partial" "$d/merged"
total=0
for s in $srcs; do
    if [ "$total" -eq 0 ]; then
        cp -a "$s" "$d/merged"
    else
        rm -rf "$d/partial"
        arm-linux-gnueabihf-gcov-tool merge -w 1,1 -o "$d/partial" "$d/merged" "$s"
        rm -rf "$d/merged"
        mv "$d/partial" "$d/merged"
    fi
    total=$((total+1))
done
rm -rf "$d/data"
mv "$d/merged" "$d/data"
names "$d/data" | cmp "$d/gcda-names.txt" -
find "$d/data" -maxdepth 1 -name '*.gcda' -printf '%f %s\n'
