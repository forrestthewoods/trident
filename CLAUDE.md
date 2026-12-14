# trident: notes for coding agents

trident is a C11 library that mirrors the three.js API so three.js demos can be ported line by line.
Read README.md ("Porting three.js code") before writing or porting code.

- Public API: `include/trident.h` only. Never expose sokol types there.
- Keep three.js names, defaults, argument order and units. When adding a feature, check three.js's
  source (npm package `three`, pinned in tests/package.json) for exact defaults and math.
- Shaders: edit `src/shaders/*.glsl`, then run `tools/compile_shaders.sh` and commit the generated `.glsl.h`.
- ShaderMaterial / custom GLSL (examples, addons): `tools/compile_shader_material.py <file>.glsl`, commit the `.glsl.h`.
  compile_shaders.sh also regenerates `src/shaders/materials/*.glsl`.
- Render targets use the GL layout (row 0 at the bottom) on every backend; the renderer flips
  D3D11/Metal target passes. Don't add per-backend y flips in shaders.
- Build: `./build.sh` (native), `./build_web.sh` (WASM, needs emcc). New examples go in `examples/<name>/main.c`.
- Test before opening a PR:
  - `tests/run_tests.sh`: CPU-side cross-check against real three.js. Add a check to both
    `tests/crosscheck.c` and `tests/crosscheck.mjs` for new math/scene/geometry features.
  - `tests/run_web_tests.sh`: renders every example in headless Chromium and diffs it against a
    three.js version of the same scene (`tests/web/three_<example>.html`). Add a reference page for new examples.
