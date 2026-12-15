#!/usr/bin/env bash
# WebAssembly + WebGL2 build with Emscripten. Requires emcc on PATH
# (install emsdk, then `source <emsdk>/emsdk_env.sh`).
#
#   ./build_web.sh            release build of every example
#   ./build_web.sh debug      debug build
#
# Output: build/web/<example>.html (+ .js/.wasm) and build/web/index.html.
# Serve the folder over HTTP, e.g.:  python3 -m http.server -d build/web 8000
set -euo pipefail
cd "$(dirname "$0")"

MODE=${1:-release}
case "$MODE" in
    debug)   OPT="-O0 -g" ;;
    release) OPT="-O2 -DNDEBUG" ;;
    *) echo "usage: $0 [debug|release]"; exit 1 ;;
esac
command -v emcc >/dev/null || { echo "emcc not found: install emsdk and source emsdk_env.sh"; exit 1; }

OUT=build/web
mkdir -p "$OUT/obj"
CFLAGS="-std=c11 -Wall -Wextra $OPT -Iinclude -Isrc -Ithird_party/sokol"
LDFLAGS="-sUSE_WEBGL2=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 --shell-file web/shell.html"

echo "building libtrident ($MODE, wasm)"
OBJS=()
for src in src/*.c; do
    obj="$OUT/obj/$(basename "${src%.c}").o"
    case "$(basename "$src")" in tri_sokol.c|tri_vendor_*.c) vendored=1 ;; *) vendored=0 ;; esac
    if [ "$vendored" = 1 ]; then
        emcc -std=c11 $OPT -Isrc -Ithird_party/sokol -Ithird_party/libwebp -c "$src" -o "$obj"
    else
        emcc $CFLAGS -c "$src" -o "$obj"
    fi
    OBJS+=("$obj")
done
rm -f "$OUT/libtrident.a"
emar rcs "$OUT/libtrident.a" "${OBJS[@]}"

LINKS=""
for dir in examples/*/; do
    name=$(basename "$dir")
    echo "building $name"
    # assets listed in examples/<name>/assets.txt (paths under assets/) are embedded
    # into the build at the same relative path, so the C code opens them unchanged
    ASSETS=""
    if [ -f "$dir"assets.txt ]; then
        while IFS= read -r asset || [ -n "$asset" ]; do
            # fetched content (e.g. assets/afterlight) may be absent: the example then says so at runtime
            [ -n "$asset" ] && [ -f "assets/$asset" ] && ASSETS="$ASSETS --embed-file assets/$asset@$asset"
        done < "$dir"assets.txt
    fi
    # assets listed in examples/<name>/stream.txt are fetched at startup instead (big content,
    # served next to the page, optionally gzipped); see web/stream_assets.js
    STREAM=""
    if [ -f "$dir"stream.txt ]; then
        list=$(grep -v '^\s*$' "$dir"stream.txt | while read -r a; do printf '["%s",%s]\n' "$a" "$(stat -c %s "assets/$a" 2>/dev/null || echo 0)"; done | paste -sd, -)
        printf 'var Module = typeof Module !== "undefined" ? Module : {};\nModule.triStreamAssets = [%s];\n' "$list" > "$OUT/$name.stream.js"
        cat web/stream_assets.js >> "$OUT/$name.stream.js"
        STREAM="--pre-js $OUT/$name.stream.js -sFORCE_FILESYSTEM=1 -sEXPORTED_RUNTIME_METHODS=FS,addRunDependency,removeRunDependency"
    fi
    emcc $CFLAGS "$dir"main.c "$OUT/libtrident.a" $LDFLAGS $ASSETS $STREAM -o "$OUT/$name.html"
    LINKS="$LINKS    <li><a href=\"$name.html\">$name</a></li>\n"
done
printf "<!doctype html>\n<meta charset=\"utf-8\">\n<title>trident examples</title>\n<h1>trident examples</h1>\n<ul>\n$LINKS</ul>\n" > "$OUT/index.html"
echo "done: $OUT/  (serve with: python3 -m http.server -d $OUT 8000)"
