#!/usr/bin/env bash
# Builds the cross-check program natively and compares its output with three.js.
# Needs a C compiler and Node.js (npm installs three.js into tests/node_modules).
set -euo pipefail
cd "$(dirname "$0")/.."
CC=${CC:-cc}
OUT=build/tests
mkdir -p "$OUT"
$CC -std=c11 -O2 -c src/tri_vendor_stb.c -o "$OUT/tri_vendor_stb.o"
WEBP_OBJS=()
for part in utils dsp dec; do
    $CC -std=c11 -O2 -Isrc -Ithird_party/libwebp -c "src/tri_vendor_webp_$part.c" -o "$OUT/tri_vendor_webp_$part.o"
    WEBP_OBJS+=("$OUT/tri_vendor_webp_$part.o")
done
$CC -std=c11 -Wall -Wextra -O2 -Iinclude -Isrc \
    tests/crosscheck.c src/tri_math.c src/tri_object3d.c src/tri_geometry.c src/tri_material.c src/tri_skeleton.c src/tri_animation.c src/tri_geometry_more.c src/tri_shape.c src/tri_earcut.c src/tri_octree.c \
    src/tri_texture.c src/tri_file.c src/tri_json.c src/tri_loader_json.c tests/stub_renderer.c "$OUT/tri_vendor_stb.o" "${WEBP_OBJS[@]}" \
    -lm -o "$OUT/crosscheck"
"$OUT/crosscheck" > "$OUT/crosscheck.json"
if [ ! -d tests/node_modules/three ]; then (cd tests && npm install --silent); fi
node tests/crosscheck.mjs "$OUT/crosscheck.json"
