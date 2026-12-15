#!/usr/bin/env bash
# Regenerates src/shaders/*.glsl.h from src/shaders/*.glsl with sokol-shdc.
# Only needed after editing a .glsl file; the generated headers are committed.
#
# sokol-shdc is fetched from https://github.com/floooh/sokol-tools-bin into
# tools/bin/ (git-ignored) the first time this runs.
set -euo pipefail
cd "$(dirname "$0")/.."

case "$(uname -s)-$(uname -m)" in
    Linux-x86_64)  PLAT=linux ;;
    Linux-aarch64) PLAT=linux_arm64 ;;
    Darwin-arm64)  PLAT=osx_arm64 ;;
    Darwin-x86_64) PLAT=osx ;;
    *) echo "unsupported host: $(uname -s)-$(uname -m)"; exit 1 ;;
esac

SHDC=tools/bin/$PLAT/sokol-shdc
if [ ! -x "$SHDC" ]; then
    echo "fetching sokol-shdc ($PLAT)..."
    mkdir -p "tools/bin/$PLAT"
    curl -fsSL -o "$SHDC" "https://raw.githubusercontent.com/floooh/sokol-tools-bin/master/bin/$PLAT/sokol-shdc"
    chmod +x "$SHDC"
fi

SLANG="glsl410:glsl300es:hlsl5:metal_macos"
for f in src/shaders/*.glsl; do
    echo "sokol-shdc $f"
    "$SHDC" --input "$f" --output "$f.h" --slang "$SLANG" --ifdef --no-log-cmdline
done

# ShaderMaterial shaders used by the library
for f in src/shaders/materials/*.glsl; do
    python3 tools/compile_shader_material.py "$f"
done
