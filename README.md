# trident

A C library that mirrors the [three.js](https://threejs.org) API, so three.js demos can be
ported to C line by line and shipped natively (Windows, Linux, macOS, later consoles) or
to the web as WebAssembly + WebGL2.

```c
#include "trident.h"

static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriMesh* cube;

static void animate(double time, void* user) {
    cube->rotation.x = (float)(time / 2000.0);
    cube->rotation.y = (float)(time / 1000.0);
    tri_renderer_render(renderer, scene, camera);
}

int main(void) {
    scene = tri_scene_new();
    camera = tri_perspective_camera_new(75, (float)tri_window_inner_width() / tri_window_inner_height(), 0.1f, 1000);
    renderer = tri_renderer_new(NULL);

    TriMeshBasicMaterial* material = tri_mesh_basic_material_new();
    material->color = tri_color_hex(0x00ff00);
    cube = tri_mesh_new(tri_box_geometry_new(1, 1, 1, 1, 1, 1), material);
    tri_object3d_add(scene, cube);
    camera->position.z = 5;

    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
```

That is the three.js manual's [first scene](https://threejs.org/manual/#en/creating-a-scene),
and it is [examples/cube/main.c](examples/cube/main.c), with the original JavaScript beside each block.

## Status

Step 1 (this skeleton) has:

- **Math**: Vector3, Quaternion, Euler (all 6 orders), Matrix4, Matrix3 normal matrix, Color with three.js color management.
- **Scene graph**: Object3D, Group, Scene, Mesh, PerspectiveCamera, OrthographicCamera, AmbientLight, DirectionalLight, PointLight; add/remove, traverse, lookAt, rotateOnAxis, translateOnAxis, world position/direction.
- **Geometry**: BufferAttribute, BufferGeometry (custom attributes, index, groups, drawRange, computeVertexNormals), BoxGeometry, PlaneGeometry, SphereGeometry.
- **Materials**: MeshBasicMaterial, MeshLambertMaterial, MeshPhongMaterial, MeshNormalMaterial, with side, transparent, opacity, depthTest, depthWrite.
- **Renderer**: WebGLRenderer-style `render(scene, camera)`, animation loop, clear color, scene background, opaque/transparent sorting, antialias.

Next: textures, MeshStandardMaterial (PBR), shadows, instancing, glTF, skinning, post-processing, and the six milestone demo ports.

## Building

No CMake. Each platform has one script that builds the library and every folder in `examples/`.

| Target | Command | Output |
| --- | --- | --- |
| Linux, macOS | `./build.sh` (or `./build.sh debug`) | `build/native/<example>` |
| Windows (MSVC, D3D11) | `build.bat` from a VS x64 Native Tools prompt | `build\native\<example>.exe` |
| Web (WASM + WebGL2) | `./build_web.sh` or `build_web.bat` (needs [emsdk](https://emscripten.org/docs/getting_started/downloads.html) `emcc` on PATH) | `build/web/<example>.html` |

Serve web builds over HTTP, for example `python3 -m http.server -d build/web 8000`, then open
http://localhost:8000.

Linux needs the X11 and GL headers: `sudo apt install build-essential libgl1-mesa-dev libx11-dev libxi-dev libxcursor-dev`.

Using trident in your own project: compile every `src/*.c` (on macOS compile `src/tri_sokol.c`
as Objective-C with `-x objective-c`), add `include/`, `src/` and `third_party/sokol/` to the
include path, and link the platform libraries listed in `build.sh` / `build.bat`.

## Rendering backends

trident renders through [sokol_gfx](https://github.com/floooh/sokol), vendored in
`third_party/sokol/` and never exposed in the public API:

| Platform | Backend |
| --- | --- |
| Web | WebGL2 (GLES3) |
| Windows | Direct3D 11 |
| macOS | Metal |
| Linux | OpenGL 4.1 core |

Define `TRI_BACKEND_GLCORE` (or `_D3D11`, `_METAL`, `_GLES3`) when compiling `src/` to override.

Shaders live in `src/shaders/*.glsl` and are compiled for every backend by
`tools/compile_shaders.sh` (or `.bat`), which fetches [sokol-shdc](https://github.com/floooh/sokol-tools).
The generated headers are committed, so you only need it after editing a shader.

## Porting three.js code

| three.js | trident |
| --- | --- |
| `new THREE.Mesh(geometry, material)` | `tri_mesh_new(geometry, material)` |
| `new THREE.BoxGeometry(1, 1, 1)` | `tri_box_geometry_new(1, 1, 1, 1, 1, 1)` (every argument is explicit) |
| `new THREE.MeshPhongMaterial({ color: 0xff0000, shininess: 50 })` | `m = tri_mesh_phong_material_new(); m->color = tri_color_hex(0xff0000); m->shininess = 50;` |
| `scene.add(mesh)` | `tri_object3d_add(scene, mesh)` |
| `mesh.position.set(1, 2, 3)` | `mesh->position = tri_vec3(1, 2, 3)` |
| `mesh.rotation.y += 0.01` | `mesh->rotation.y += 0.01f` |
| `camera.lookAt(0, 0, 0)` | `tri_object3d_look_at(camera, 0, 0, 0)` |
| `camera.updateProjectionMatrix()` | `tri_camera_update_projection_matrix(camera)` |
| `scene.background = new THREE.Color(0x111111)` | `scene->background = tri_color_hex(0x111111); scene->hasBackground = true;` |
| `v.add(w)` | `v = tri_vec3_add(v, w)` (math types are values) |
| `window.innerWidth` | `tri_window_inner_width()` |
| `window.addEventListener('resize', fn)` | `tri_window_add_resize_listener(fn, user)` |
| `renderer.setAnimationLoop(animate)` | `tri_renderer_set_animation_loop(renderer, animate, user)`, called last in `main` |

Rules of thumb:

- Struct fields keep the three.js names (`matrixWorld`, `castShadow`, `renderOrder`), so field
  access reads the same. Functions are `tri_<class>_<method>` in snake_case.
- Every scene object starts with the same Object3D fields, so any of them can be passed where a
  function takes `void* object`. The functions check the type at runtime and log an error on misuse.
- Hex colors are sRGB and are converted to linear, as in three.js. Light intensities use three.js's
  physically based units, so the same numbers give the same picture.
- `rotation` and `quaternion` stay in sync lazily: whichever you changed last wins at the next matrix update.
- `tri_renderer_set_animation_loop` starts the main loop. On desktop it blocks until the window
  closes; on the web it returns at once and the browser drives the loop, so put nothing after it.
- Memory is explicit: `tri_object3d_free` (frees children too), `tri_buffer_geometry_dispose`,
  `tri_material_dispose`. Freeing a mesh does not free its geometry or material, as in three.js.

## Tests

- `tests/run_tests.sh` runs about 70 math, scene-graph, geometry and color checks through trident
  and through the real three.js (via npm), and compares every number (2,600+ values).
- `tests/run_web_tests.sh` builds the WebAssembly examples, renders each one in headless Chromium
  with a fixed clock, renders the same scene written in three.js (`tests/web/three_<example>.html`),
  and compares the two images pixel by pixel. Needs Playwright with Chromium.
- Native builds have test hooks: `TRI_FIXED_TIMESTEP_MS=16.6667 TRI_SCREENSHOT=out.ppm TRI_SCREENSHOT_FRAME=90 ./build/native/cube`
  renders 90 fixed-step frames, saves a screenshot and quits (GL backends).

## Layout

```
include/trident.h        the whole public API
src/                     implementation (math, scene graph, geometry, materials, renderer, app)
src/shaders/             material shaders (.glsl) and their generated headers
third_party/sokol/       vendored sokol headers
examples/<name>/main.c   one folder per example; every build script builds them all
web/shell.html           page template for web builds
tests/                   three.js cross-checks and browser pixel tests
tools/                   shader compiler scripts
```

## License

MIT, see [LICENSE](LICENSE). trident adapts parts of three.js (MIT) and vendors sokol (zlib);
see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
