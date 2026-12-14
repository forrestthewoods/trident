#!/usr/bin/env bash
# Native build for Linux and macOS. No CMake, no dependencies beyond a C compiler.
#
#   ./build.sh            release build of the library and every example
#   ./build.sh debug      debug build
#
# Output: build/native/libtrident.a and build/native/<example>
# Linux needs the X11/GL dev packages, e.g. on Ubuntu:
#   sudo apt install build-essential libgl1-mesa-dev libx11-dev libxi-dev libxcursor-dev
set -euo pipefail
cd "$(dirname "$0")"

MODE=${1:-release}
CC=${CC:-cc}
case "$MODE" in
    debug)   OPT="-O0 -g" ;;
    release) OPT="-O2 -DNDEBUG" ;;
    *) echo "usage: $0 [debug|release]"; exit 1 ;;
esac

OUT=build/native
mkdir -p "$OUT/obj"
CFLAGS="-std=c11 -Wall -Wextra $OPT -Iinclude -Isrc -Ithird_party/sokol"

if [ "$(uname -s)" = "Darwin" ]; then
    SOKOL_FLAGS="-x objective-c -fobjc-arc"
    LIBS="-framework Cocoa -framework QuartzCore -framework Metal -framework MetalKit -lm"
else
    SOKOL_FLAGS="-D_GNU_SOURCE"
    LIBS="-lX11 -lXi -lXcursor -lGL -ldl -lpthread -lm"
fi

echo "building libtrident ($MODE)"
OBJS=()
for src in src/*.c; do
    obj="$OUT/obj/$(basename "${src%.c}").o"
    case "$(basename "$src")" in tri_sokol.c|tri_vendor_*.c) vendored=1 ;; *) vendored=0 ;; esac
    if [ "$vendored" = 1 ]; then
        # vendored third-party code: compile without our warning flags
        $CC -std=c11 $OPT -Isrc -Ithird_party/sokol -Ithird_party/libwebp $SOKOL_FLAGS -c "$src" -o "$obj"
    else
        $CC $CFLAGS -c "$src" -o "$obj"
    fi
    OBJS+=("$obj")
done
rm -f "$OUT/libtrident.a"
ar rcs "$OUT/libtrident.a" "${OBJS[@]}"

for dir in examples/*/; do
    name=$(basename "$dir")
    echo "building $name"
    $CC $CFLAGS "$dir"main.c "$OUT/libtrident.a" $LIBS -o "$OUT/$name"
done
# examples open assets relative to the executable (see src/tri_file.c)
rm -rf "$OUT/assets"
cp -R assets "$OUT/assets"
echo "done: $OUT/"
