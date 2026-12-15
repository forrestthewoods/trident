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

Working and tested against three.js:

- **Math**: Vector2/3/4, Quaternion (incl. `random`, `setFromUnitVectors`), Euler (all 6 orders), Matrix4, Matrix3, Color with three.js color management, a seedable `Math.random` replacement (`tri_math_random`) and MathUtils `randFloat`/`randFloatSpread`/`randInt`.
- **Scene graph**: Object3D, Group, Scene, Mesh, InstancedMesh (`setMatrixAt`, `setColorAt`), PerspectiveCamera, OrthographicCamera, AmbientLight, HemisphereLight, DirectionalLight, PointLight, SpotLight, LineSegments, Line, CameraHelper; add/remove, traverse, lookAt, applyMatrix4, rotateOnAxis, translateOnAxis, world position/direction.
- **Geometry**: BufferAttribute, InstancedBufferAttribute, BufferGeometry (custom attributes, index, groups, drawRange, computeVertexNormals, applyMatrix4, translate/rotate/scale/center, clone), Box/Plane/Sphere/Torus/TorusKnot geometry, `BufferGeometryUtils.mergeGeometries`, BufferGeometryLoader (three.js JSON).
- **Materials**: MeshBasic, MeshLambert, MeshPhong, MeshNormal, LineBasic, and ShaderMaterial (three.js GLSL compiled ahead of time, see below), with side, transparent, opacity, blending, depthTest/Write, vertexColors, flatShading.
- **Renderer**: `render(scene, camera)`, animation loop, clear color, scene background, opaque/transparent sorting, antialias, instanced drawing, shadow maps (Basic, PCF and VSM with `blurSamples`) for directional and spot lights, `autoClear` / `clear` / `clearDepth` for overlays, one precompiled program per material type and vertex layout (no runtime shader compilation).
- **Environment**: `scene.environment` / `scene.background` from an equirect texture, PMREMGenerator (r187 GGX VNDF + integration levels), CubeCamera, cube render targets with generated mipmaps, background blurriness/intensity.
- **Animation**: AnimationMixer, AnimationAction (weights, fades, cross-fades with warping, loop/finished events, LoopOnce/Repeat/PingPong, additive blending), AnimationClip, Vector/Quaternion/Number KeyframeTracks (discrete, linear, glTF cubic spline).
- **Post-processing**: EffectComposer, RenderPass, ShaderPass, UnrealBloomPass, OutputPass, FullScreenQuad, custom passes (TRI_PASS_FIELDS + methods).
- **More geometry**: Cylinder, Cone, Circle, Ring, Lathe, Capsule, RoundedBox (addon), and Shape / Path with line, quadratic, cubic, spline and ellipse curves, holes, ShapeGeometry and ExtrudeGeometry with bevels (earcut triangulation). All cross-checked vertex for vertex against three.js.
- **Overlay UI** (trident-specific, since three.js demos use HTML): immediate-mode `tri_ui_*` panels, SDF text with an embedded font, buttons, toggles and sliders drawn over the frame. `tri_url_search_param` reads the page query (`?ui=0` hides example overlays in tests).
- **First-person and collision**: PointerLockControls, pointer lock and `KeyboardEvent.code` input, `performance.now()`, Capsule, Sphere, Octree (capsule / sphere / box / ray queries) and OctreeHelper, all from three.js's addons.
- **GPGPU**: GPUComputationRenderer (float ping-pong render targets, variables with dependencies, vertex-shader texture reads). Compute programs use `#include <gpucomputation_vertex>`; work that three.js does on the GPU during init runs at the start of the first frame.
- **Skinning**: Bone, Skeleton (bone texture), SkinnedMesh (GPU skinning, shadows), SkeletonHelper.
- **Loaders**: GLTFLoader (cgltf: meshes, PBR materials, textures and samplers, node hierarchy, skins, animations), UltraHDRLoader (gain-map JPEG HDR), Box3. TextureLoader decodes PNG, JPEG and WebP (lossy, lossless, alpha; vendored libwebp decoder), and GLTFLoader reads EXT_texture_webp.
- **Addons**: OrbitControls (mouse, wheel, touch, damping, autoRotate), Timer, ShadowMapViewer (without the name label), Stats.
- **Input**: pointer, wheel and key events in CSS pixels via `tri_window_add_event_listener`.

MeshStandardMaterial (r187 PBR with the DFG LUT), textures, render targets and ACES tone mapping are
covered by the loader_gltf pixel test. Written but not yet pixel-tested: TextureLoader / RGBELoader, fog.

Next: GPGPU (milestone demo 6), then the roadmap to the Afterlight demo.

### Examples

| example | three.js original | notes |
| --- | --- | --- |
| [cube](examples/cube/main.c) | manual: creating a scene | |
| [materials](examples/materials/main.c) | (trident test scene) | every material type and light |
| [instancing_performance](examples/instancing_performance/main.c) | [webgl_instancing_performance](https://threejs.org/examples/#webgl_instancing_performance) | keys 1/2/3 switch method, +/- change the count (the original uses lil-gui) |
| [shadowmap_viewer](examples/shadowmap_viewer/main.c) | [webgl_shadowmap_viewer](https://threejs.org/examples/#webgl_shadowmap_viewer) | light name labels are not drawn |
| [shadowmap_vsm](examples/shadowmap_vsm/main.c) | [webgl_shadowmap_vsm](https://threejs.org/examples/#webgl_shadowmap_vsm) | no lil-gui; keys 1 / 2 cycle radius and blur samples |
| [games_fps](examples/games_fps/main.c) | [games_fps](https://threejs.org/examples/#games_fps) | no lil-gui; O toggles the OctreeHelper |
| [loader_gltf](examples/loader_gltf/main.c) | [webgl_loader_gltf](https://threejs.org/examples/#webgl_loader_gltf) | `[` / `]` change backgroundBlurriness (the original uses lil-gui); loads synchronously |
| [animation_skinning_blending](examples/animation_skinning_blending/main.c) | [webgl_animation_skinning_blending](https://threejs.org/examples/#webgl_animation_skinning_blending) | keys 1-4 cross-fade, K skeleton, P pause, N step, +/- speed (the original uses lil-gui) |
| [postprocessing_unreal_bloom](examples/postprocessing_unreal_bloom/main.c) | [webgl_postprocessing_unreal_bloom](https://threejs.org/examples/#webgl_postprocessing_unreal_bloom) | T/G threshold, S/X strength, R/F radius, E/D exposure (the original uses lil-gui) |
| [pool_hall](examples/pool_hall/main.c) | (trident demo scene, Phase 1 of the roadmap) | walkable greybox pool hall: click to enter, WASD / Shift / Space, Esc for the menu; the pixel test compares the title fly-through with a three.js rebuild (`tests/web/three_pool_hall.html`) |
| [lighting_probe_grid](examples/lighting_probe_grid/main.c) | (trident test scene) | three.js r187's `LightProbeGridWebGL` (addons/lighting): an SH L2 probe atlas in a Data3DTexture lighting Lambert, Phong and Standard per fragment; filled from coefficients because `bake()` isn't ported yet |
| [afterlight](examples/afterlight/main.c) | (trident demo, built from Afterlight's content) | the Piscine des Ormes hall with Afterlight's real scene (3.7M vertices, 106 materials), textures and baked probe volume, fetched and packed by `python3 tools/afterlight/fetch_content.py`. The probes become a LightProbeGrid (per-pixel GI); Afterlight's sun with cached PCSS shadows; a final pass (`post.glsl`) adds half-resolution sun shafts through the shadow map, screen-space reflections on wet and glossy floors, the basin's tiles and algae, Afterlight's baked reflection probes where reflections leave the screen, temporal anti-aliasing (jittered camera, reprojected history), half-resolution ambient occlusion from the depth buffer, auto exposure (AutoExposurePass metering), and a lens (distortion, fringe, vignette, sun star, rounded gate, grain). Capsule walking; mouse/keyboard or touch. The web build streams about 59 MB of content at startup (`stream.txt`). URL knobs: `post=0`, `pgrid=0`, `gi`, `gt`, `sun`, `exp`, `density`, `haze`, `shafts=0`, `reflections=0`, `algae`, `wet`, `contrast`, `saturation`, `wb=r,g,b`, `ae=ref,strength,maxEV`, `frame=0`, `ao=radius,strength`, `taa=0`, `quality=0.5|1` (narrow screens default to 0.5), `roof` (tone of the roof underside, default 0.45), `bench=1` (fixed 20 s flight, frame-time readout; also in the pause menu). A corner readout always shows GPU time per frame (WebGL timer queries, where the browser has them), the frame interval and CPU time; `ui=0` hides it, `pose=x,y,z,yaw,pitch` |
| [gpgpu_birds](examples/gpgpu_birds/main.c) | [webgl_gpgpu_birds](https://threejs.org/examples/#webgl_gpgpu_birds) | pointer scares the flock; Q/A separation, W/S alignment, E/D cohesion (the original uses lil-gui) |

Assets live in `assets/` at the same paths as in three.js's `examples/` folder, and each example
lists the ones it needs in `examples/<name>/assets.txt` (embedded in web builds, copied next to
native builds).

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
| `renderer.toneMapping = THREE.ACESFilmicToneMapping` | `renderer->toneMapping = TRI_ACES_FILMIC_TONE_MAPPING` (renderer fields are public) |
| `new THREE.InstancedMesh(g, m, 1000)` | `tri_instanced_mesh_new(g, m, 1000)` |
| `mesh.setMatrixAt(i, matrix)` | `tri_instanced_mesh_set_matrix_at(mesh, i, &matrix)` |
| `Math.random()` | `tri_math_random()` (seedable with `tri_math_random_seed`) |
| `new BufferGeometryLoader().load(url, cb)` | `g = tri_buffer_geometry_loader_load(path)` (synchronous) |
| `new OrbitControls(camera, renderer.domElement)` | `tri_orbit_controls_new(camera)`; call `tri_orbit_controls_update(c, 0)` per frame |
| `element.addEventListener('pointerdown', fn)` | `tri_window_add_event_listener(fn, user)` (one callback gets every input event) |

| `new THREE.ShaderMaterial({ uniforms, vertexShader, fragmentShader })` | put the two shaders in a `.glsl` file, run `tools/compile_shader_material.py` on it, then `tri_shader_material_new(&tri_shader_<name>)` |
| `material.uniforms.time.value = t` | `tri_shader_material_set_float(material, "time", t)` (also `_vec2/3/4`, `_color`, `_mat3/4`, `_texture`) |
| `new THREE.Timer()`; `timer.update()` | `timer = tri_timer()`; `tri_timer_update(&timer, time)` with the animation loop's time |
| `new UltraHDRLoader().load(url, cb)` | `t = tri_ultrahdr_loader_load(path)` (synchronous) |
| `scene.environment = texture` (equirect) | `scene->environment = t` (texture `mapping = TRI_EQUIRECTANGULAR_REFLECTION_MAPPING`); PMREM is built on first render |
| `new GLTFLoader().load(url, gltf => scene.add(gltf.scene))` | `TriGLTF* gltf = tri_gltf_loader_load(path); tri_object3d_add(scene, gltf->scene);` |
| `new THREE.Box3().setFromObject(o)` | `TriBox3 b = tri_box3_set_from_object(o)` (value type, like the math types) |
| `mixer = new THREE.AnimationMixer(model)`; `mixer.clipAction(clip)` | `mixer = tri_animation_mixer_new(model)`; `tri_animation_mixer_clip_action(mixer, clip, NULL)` |
| `action.play()`, `a.crossFadeTo(b, 1, true)`, `action.setEffectiveWeight(w)` | `tri_animation_action_play(a)`, `tri_animation_action_cross_fade_to(a, b, 1, true)`, `tri_animation_action_set_effective_weight(a, w)` |
| `mixer.addEventListener('loop', fn)` | `tri_animation_mixer_add_event_listener(mixer, "loop", fn, user)` |
| `gltf.animations[0]` | `gltf->animations[0]` (`gltf->animationCount`) |
| `new THREE.SkeletonHelper(model)` | `tri_skeleton_helper_new(model)` |
| `composer = new EffectComposer(renderer)`; `composer.addPass(new RenderPass(scene, camera))` | `composer = tri_effect_composer_new(renderer, NULL)`; `tri_effect_composer_add_pass(composer, tri_render_pass_new(scene, camera))` |
| `new UnrealBloomPass(new THREE.Vector2(w, h), 1.5, 0.4, 0.85)`, `new OutputPass()` | `tri_unreal_bloom_pass_new(tri_vec2(w, h), 1.5f, 0.4f, 0.85f)`, `tri_output_pass_new()` |
| `gpu = new GPUComputationRenderer(32, 32, renderer)`; `v = gpu.addVariable('texturePosition', shaderText, tex)` | `gpu = tri_gpu_computation_renderer_new(32, 32, renderer)`; `v = tri_gpu_computation_renderer_add_variable(gpu, "texturePosition", &tri_shader_my_program, tex)` (shader compiled ahead of time; declare the dependency samplers and `resolution` yourself) |
| `composer.render()` | `tri_effect_composer_render(composer, delta)` |
| `new THREE.CubeCamera(near, far, rt)`; `cubeCamera.update(renderer, scene)` | `tri_cube_camera_new(near, far, rt)`; `tri_cube_camera_update(cam, renderer, scene)` |

ShaderMaterial shaders stay in three.js's WebGL dialect: loose `uniform`s, `sampler2D`,
`varying`, `texture2D`, `gl_FragColor`, and the built-ins three.js declares for you
(`projectionMatrix`, `modelViewMatrix`, `modelMatrix`, `viewMatrix`, `normalMatrix`,
`cameraPosition`, `position`, `normal`, `uv`). The tool rewrites them for sokol-shdc and compiles
them for every backend, so nothing is compiled at runtime. The generated `.glsl.h` is committed.
Example: `src/shaders/materials/shadow_map_viewer.glsl`.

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

- `tests/run_tests.sh` runs about 95 math, scene-graph, geometry, loader and color checks through
  trident and through the real three.js (via npm), and compares every number (17,000+ values).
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
src/shaders/materials/   ShaderMaterial shaders used by the library (compile_shader_material.py)
third_party/sokol/       vendored sokol headers
third_party/stb/         vendored stb_image
third_party/libwebp/     vendored libwebp decoder (compiled by src/tri_vendor_webp_*.c)
third_party/cgltf/       vendored cgltf
assets/                  example assets, at three.js's examples/ paths
examples/<name>/main.c   one folder per example; every build script builds them all
examples/<name>/assets.txt  assets the example loads (optional)
web/shell.html           page template for web builds
tests/                   three.js cross-checks and browser pixel tests
tools/                   shader compiler scripts (compile_shaders.sh, compile_shader_material.py)
```

## License

MIT, see [LICENSE](LICENSE). trident adapts parts of three.js (MIT) and vendors sokol (zlib);
see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
