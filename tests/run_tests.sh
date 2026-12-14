#!/usr/bin/env bash
# Builds the cross-check program natively and compares its output with three.js.
# Needs a C compiler and Node.js (npm installs three.js into tests/node_modules).
set -euo pipefail
cd "$(dirname "$0")/.."
CC=${CC:-cc}
OUT=build/tests
mkdir -p "$OUT"
$CC -std=c11 -Wall -Wextra -O2 -Iinclude -Isrc \
    tests/crosscheck.c src/tri_math.c src/tri_object3d.c src/tri_geometry.c src/tri_material.c tests/stub_renderer.c \
    -lm -o "$OUT/crosscheck"
"$OUT/crosscheck" > "$OUT/crosscheck.json"
if [ ! -d tests/node_modules/three ]; then (cd tests && npm install --silent); fi
node tests/crosscheck.mjs "$OUT/crosscheck.json"
