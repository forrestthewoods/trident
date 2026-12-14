# Third-party notices

## sokol (vendored in third_party/sokol)

https://github.com/floooh/sokol, zlib/libpng license. The full text is in [third_party/sokol/LICENSE](third_party/sokol/LICENSE).

## stb_image (vendored in third_party/stb)

https://github.com/nothings/stb, by Sean Barrett. Public domain (Unlicense) or MIT, at your choice;
the license text is at the end of [third_party/stb/stb_image.h](third_party/stb/stb_image.h).

## stb_truetype (vendored in third_party/stb)

https://github.com/nothings/stb v1.28, by Sean Barrett. Public domain (Unlicense) or MIT, at your
choice; the license text is at the end of [third_party/stb/stb_truetype.h](third_party/stb/stb_truetype.h).
Bakes the overlay UI font (src/tri_ui.c).

## Space Grotesk (embedded in src/tri_ui_font.h)

https://github.com/floriankarsten/space-grotesk, SpaceGrotesk-Medium.ttf, Copyright 2020 The Space
Grotesk Project Authors. SIL Open Font License 1.1: [third_party/fonts/OFL.txt](third_party/fonts/OFL.txt).
src/tri_ui_font.h is the font file as a C array (tools/embed_file.py).

## earcut (ported in src/tri_earcut.c)

A C port of https://github.com/mapbox/earcut v3.0.2 (the copy three.js r187 bundles).

ISC License

Copyright (c) 2016-2024, Mapbox

Permission to use, copy, modify, and/or distribute this software for any purpose
with or without fee is hereby granted, provided that the above copyright notice
and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND ISC DISCLAIMS ALL WARRANTIES WITH REGARD TO
THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS.
IN NO EVENT SHALL ISC BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR
CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA
OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

## cgltf (vendored in third_party/cgltf)

https://github.com/jkuhlmann/cgltf v1.15, by Johannes Kuhlmann. MIT license; the text is at the end of
[third_party/cgltf/cgltf.h](third_party/cgltf/cgltf.h).

## libwebp (vendored in third_party/libwebp)

https://github.com/webmproject/libwebp v1.5.0, decoder sources only (src/dec, src/dsp, src/utils,
src/webp, plus two encoder headers the decoder includes), unmodified. BSD-3-Clause license with an
additional patent grant: [third_party/libwebp/COPYING](third_party/libwebp/COPYING) and
[third_party/libwebp/PATENTS](third_party/libwebp/PATENTS). Compiled by src/tri_vendor_webp_*.c.

## Example assets (assets/)

Copied from three.js's `examples/` folder (r187), at the same paths, and covered by the three.js
license below unless noted otherwise:

- `models/json/suzanne_buffergeometry.json`: Suzanne, the Blender monkey, as exported in the three.js repository.
- `textures/equirectangular/royal_esplanade_2k.hdr.jpg`: Royal Esplanade HDRI from Poly Haven (CC0), as the UltraHDR JPEG in three.js.
- `models/gltf/PrimaryIonDrive.glb`: the ion drive model from three.js's examples (r187).
- `models/gltf/Soldier.glb`: the soldier character from three.js's examples (r187).
- `models/gltf/collision-world.glb`: the games_fps level from three.js's examples (r187).
- `models/gltf/DamagedHelmet/`: "Battle Damaged Sci-fi Helmet - PBR" by theblueturtle_, from the
  Khronos glTF-Sample-Assets repository. Its LICENSE lists CC-BY 4.0 and CC-BY-NC 4.0
  (https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/DamagedHelmet). Fine for
  examples and tests; check before shipping it in a commercial product.

## three.js

https://github.com/mrdoob/three.js. trident mirrors the three.js API, and adapts parts of its
implementation: the math library (src/tri_math.c), the geometry generators (src/tri_geometry.c),
and lighting / color-space shader functions from ShaderChunk (src/shaders/tri_shaders.glsl), the
DFG lookup table (src/tri_dfg_lut.h), OrbitControls (src/tri_controls.c), CameraHelper
(src/tri_object3d.c), ShadowMapViewer (src/tri_shadow_map_viewer.c, src/shaders/materials/),
PMREMGenerator and CubeCamera (src/tri_environment.c, src/shaders/materials/environment.glsl,
src/shaders/chunks/), UltraHDRLoader (src/tri_loader_ultrahdr.c), GLTFLoader's scene
construction (src/tri_loader_gltf.c), the animation system (src/tri_animation.c), post-processing (src/tri_postprocessing.c,
src/shaders/materials/postprocessing.glsl) and
Skeleton / SkinnedMesh / SkeletonHelper (src/tri_skeleton.c).

```
The MIT License

Copyright © 2010-2026 three.js authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## Afterlight content (examples/afterlight)

`examples/afterlight` renders content from Afterlight, "Piscine des Ormes"
(https://afterlight-piscine-des-ormes.openai.chatgpt.site/), by Thomas Ricouard: its generated
scene (geometry and materials), its baked probe grid and its textures. Its author has said
anyone may use the Afterlight content. The content is not stored in this repository;
`tools/afterlight/fetch_content.py` downloads the textures, exports the scene from the running
demo as data, and packs it into `assets/afterlight/` (git-ignored). No Afterlight code or
shaders are used: trident's code is its own.
