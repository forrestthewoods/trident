# Third-party notices

## sokol (vendored in third_party/sokol)

https://github.com/floooh/sokol, zlib/libpng license. The full text is in [third_party/sokol/LICENSE](third_party/sokol/LICENSE).

## stb_image (vendored in third_party/stb)

https://github.com/nothings/stb, by Sean Barrett. Public domain (Unlicense) or MIT, at your choice;
the license text is at the end of [third_party/stb/stb_image.h](third_party/stb/stb_image.h).

## Example assets (assets/)

Copied from three.js's `examples/` folder (r187), at the same paths, and covered by the three.js
license below unless noted otherwise:

- `models/json/suzanne_buffergeometry.json`: Suzanne, the Blender monkey, as exported in the three.js repository.

## three.js

https://github.com/mrdoob/three.js. trident mirrors the three.js API, and adapts parts of its
implementation: the math library (src/tri_math.c), the geometry generators (src/tri_geometry.c),
and lighting / color-space shader functions from ShaderChunk (src/shaders/tri_shaders.glsl), the
DFG lookup table (src/tri_dfg_lut.h), OrbitControls (src/tri_controls.c), CameraHelper
(src/tri_object3d.c) and ShadowMapViewer (src/tri_shadow_map_viewer.c, src/shaders/materials/).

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
