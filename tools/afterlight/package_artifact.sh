#!/usr/bin/env bash
# Package the afterlight example as an artifact folder whose files are all text or images:
# index.html + index.js (glue) + index.wasm.png-N.png, and binary assets as PNG parts.
set -euo pipefail
DEST=${1:?usage: package_artifact.sh <output folder>}
cd "$(dirname "$0")/../.."
source ~/emsdk/emsdk_env.sh >/dev/null 2>&1
./build_web.sh >/tmp/bw.log 2>&1 || { tail -20 /tmp/bw.log; exit 1; }
rm -rf "$DEST"; mkdir -p "$DEST"; T=$(mktemp -d)
emcc -std=c11 -O2 -DNDEBUG -Iinclude -Isrc -Ithird_party/sokol examples/afterlight/main.c build/web/libtrident.a \
  -sUSE_WEBGL2=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB \
  --pre-js build/web/afterlight.stream.js -sFORCE_FILESYSTEM=1 \
  -sEXPORTED_RUNTIME_METHODS=FS,addRunDependency,removeRunDependency -o "$T/index.js"
cp "$T/index.js" "$DEST/index.js"
python3 tools/pack_png_parts.py "$T/index.wasm" "$DEST/index.wasm"
python3 - "$DEST/index.html" <<'PY'
import sys
s = open('web/shell_parts.html').read()
s = s.replace('{{{ PNG_PARTS }}}', open('web/png_parts.js').read())
s = s.replace('{{{ TITLE }}}', 'trident: Afterlight pool hall (real scene)')
s = s.replace('{{{ SEARCH }}}', 'A walkable real-time 3D render of an abandoned indoor swimming pool hall with baked global illumination, sun shafts, wet floors and reflections, running on the trident C graphics library compiled to WebAssembly. Move with keys or touch; the pause menu has a speed test.')
open(sys.argv[1], 'w').write(s)
PY
grep -v '^\s*$' examples/afterlight/stream.txt | while read -r a; do
  mkdir -p "$DEST/$(dirname "$a")"
  if [[ "$a" == *.gz ]]; then python3 tools/pack_png_parts.py "assets/$a" "$DEST/$a"
  else cp "assets/$a" "$DEST/$a"; fi
done
rm -rf "$T"; du -sb "$DEST"
