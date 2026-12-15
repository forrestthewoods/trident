// Overlay UI (tri_ui_*): rounded rectangles and signed-distance-field text, in screen pixels.
// Compiled with tools/compile_shaders.sh.


@vs vs_ui
layout(binding=0) uniform ui_vs_params {
    vec4 viewport;          // xy: 2 / framebuffer size in pixels
};
layout(location=0) in vec2 position;    // framebuffer pixels, top-left origin
layout(location=1) in vec2 texcoord;    // atlas uv (text)
layout(location=2) in vec4 color0;      // premultiplied below
layout(location=3) in vec4 params;      // rect: (local x, local y) from the center; text: unused
layout(location=4) in vec4 shape;       // x: 0 rect / 1 text, y: corner radius, zw: rect half size
out vec2 uv;
out vec4 color;
out vec4 local;
out vec4 shp;
void main() {
    gl_Position = vec4(position.x * viewport.x - 1.0, 1.0 - position.y * viewport.y, 0.0, 1.0);
    uv = texcoord;
    color = color0;
    local = params;
    shp = shape;
}
@end

@fs fs_ui
layout(binding=0) uniform texture2D fontAtlas;
layout(binding=0) uniform sampler fontSampler;
layout(binding=1) uniform ui_fs_params {
    vec4 sdf;               // x: atlas on-edge value, y: distance scale (atlas units per pixel)
};
in vec2 uv;
in vec4 color;
in vec4 local;
in vec4 shp;
out vec4 frag_color;
void main() {
    float coverage;
    if (shp.x < 0.5) {
        // rounded rectangle: signed distance to the edge, anti-aliased over one pixel
        vec2 q = abs(local.xy) - shp.zw + vec2(shp.y);
        float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - shp.y;
        coverage = clamp(0.5 - d, 0.0, 1.0);
    } else {
        // SDF glyph: the atlas holds distance (stb_truetype onedge / pixel_dist_scale)
        float dist = texture(sampler2D(fontAtlas, fontSampler), uv).r;
        float w = max(fwidth(dist), 1e-4);
        coverage = smoothstep(sdf.x - w * 0.7, sdf.x + w * 0.7, dist);
    }
    float a = color.a * coverage;
    frag_color = vec4(color.rgb * a, a);
}
@end

@program ui vs_ui fs_ui
