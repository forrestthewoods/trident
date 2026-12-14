/* tri_ui.c -- the overlay UI (tri_ui_*): immediate-mode panels, text, buttons, toggles and
   sliders drawn over the frame after everything else.

   three.js demos build their menus in HTML; trident has no DOM, so this is trident's own small
   API. Widgets are declared every frame from the animation loop, in CSS pixels from the
   top-left corner. Shapes are rounded rectangles evaluated as signed distances in the
   fragment shader; text uses a signed-distance-field atlas baked at startup with
   stb_truetype from the embedded Space Grotesk font (SIL OFL 1.1), so it stays sharp at
   any size and pixel ratio. */
#include "tri_internal.h"
#include "tri_sokol_config.h"
#include "sokol_gfx.h"
#include "sokol_app.h"
#include "shaders/tri_ui.glsl.h"
#include "../third_party/stb/stb_truetype.h"
#include "tri_ui_font.h"
#include <math.h>
#include <string.h>

#define TRI_UI_MAX_QUADS   8192
#define TRI_UI_ATLAS_SIZE  512
#define TRI_UI_BAKE_PX     40.0f   /* glyph height the atlas is baked at */
#define TRI_UI_SDF_PAD     6
#define TRI_UI_ONEDGE      128
#define TRI_UI_FIRST_CHAR  32
#define TRI_UI_CHAR_COUNT  96      /* ASCII 32..127 (127 draws as a box) */
#define TRI_UI_MAX_WIDGETS 256

typedef struct TriUiVertex {
    float x, y, u, v;
    float r, g, b, a;
    float lx, ly, unused0, unused1;
    float kind, radius, hw, hh;
} TriUiVertex;

typedef struct TriUiGlyph {
    float u0, v0, u1, v1;     /* atlas uv */
    float xoff, yoff, w, h;   /* bake pixels, relative to the pen on the baseline */
    float advance;
} TriUiGlyph;

static struct {
    bool          ready, failed;
    stbtt_fontinfo font;
    float         bakeScale, ascent, descent, lineGap;
    TriUiGlyph    glyphs[TRI_UI_CHAR_COUNT];
    sg_image      atlas;
    sg_view       atlasView;
    sg_sampler    sampler;
    sg_shader     shader;
    sg_buffer     vbuf;
    sg_pipeline   pip;
    struct { int color, depth, samples; } pipFormat;
    TriUiVertex*  verts;
    int           vertCount;
    /* input, in CSS pixels */
    float         mouseX, mouseY;
    bool          mouseDown, pressed, released;
    uint32_t      active;               /* widget the press started on */
    uint32_t      hot;                  /* widget under the pointer this frame */
    /* widget rects from the previous frame, for tri_ui_wants_pointer */
    float         rects[2][TRI_UI_MAX_WIDGETS][4];
    int           rectCount[2];
    int           frame;
} ui;

/* -------------------------------------------------------------------------- */
/* Font atlas                                                                  */
/* -------------------------------------------------------------------------- */

static bool tri__ui_bake_font(uint8_t* pixels) {
    if (!stbtt_InitFont(&ui.font, tri__ui_font_ttf, stbtt_GetFontOffsetForIndex(tri__ui_font_ttf, 0))) return false;
    ui.bakeScale = stbtt_ScaleForPixelHeight(&ui.font, TRI_UI_BAKE_PX);
    int ascent, descent, lineGap;
    stbtt_GetFontVMetrics(&ui.font, &ascent, &descent, &lineGap);
    ui.ascent = ascent * ui.bakeScale;
    ui.descent = descent * ui.bakeScale;
    ui.lineGap = lineGap * ui.bakeScale;
    int penX = 1, penY = 1, rowH = 0;
    for (int i = 0; i < TRI_UI_CHAR_COUNT; i++) {
        int cp = TRI_UI_FIRST_CHAR + i;
        int advance, lsb;
        stbtt_GetCodepointHMetrics(&ui.font, cp == 127 ? 0x25A1 : cp, &advance, &lsb);
        TriUiGlyph* g = &ui.glyphs[i];
        g->advance = advance * ui.bakeScale;
        int w = 0, h = 0, xoff = 0, yoff = 0;
        unsigned char* sdf = stbtt_GetCodepointSDF(&ui.font, ui.bakeScale, cp, TRI_UI_SDF_PAD, TRI_UI_ONEDGE,
                                                   (float)TRI_UI_ONEDGE / TRI_UI_SDF_PAD, &w, &h, &xoff, &yoff);
        if (!sdf) continue; /* space */
        if (penX + w + 1 > TRI_UI_ATLAS_SIZE) { penX = 1; penY += rowH + 1; rowH = 0; }
        if (penY + h + 1 > TRI_UI_ATLAS_SIZE) { stbtt_FreeSDF(sdf, NULL); return false; }
        for (int y = 0; y < h; y++) memcpy(pixels + (size_t)(penY + y) * TRI_UI_ATLAS_SIZE + penX, sdf + (size_t)y * w, (size_t)w);
        stbtt_FreeSDF(sdf, NULL);
        g->u0 = (float)penX / TRI_UI_ATLAS_SIZE;
        g->v0 = (float)penY / TRI_UI_ATLAS_SIZE;
        g->u1 = (float)(penX + w) / TRI_UI_ATLAS_SIZE;
        g->v1 = (float)(penY + h) / TRI_UI_ATLAS_SIZE;
        g->xoff = (float)xoff;
        g->yoff = (float)yoff;
        g->w = (float)w;
        g->h = (float)h;
        penX += w + 1;
        if (h > rowH) rowH = h;
    }
    return true;
}

static bool tri__ui_setup(void) {
    if (ui.ready) return true;
    if (ui.failed || !sg_isvalid()) return false;
    uint8_t* pixels = (uint8_t*)tri__alloc(TRI_UI_ATLAS_SIZE * TRI_UI_ATLAS_SIZE);
    if (!tri__ui_bake_font(pixels)) {
        TRI_LOG_ERROR("tri_ui: could not bake the UI font");
        tri__free(pixels);
        ui.failed = true;
        return false;
    }
    ui.atlas = sg_make_image(&(sg_image_desc){
        .width = TRI_UI_ATLAS_SIZE, .height = TRI_UI_ATLAS_SIZE, .pixel_format = SG_PIXELFORMAT_R8,
        .data = { pixels, TRI_UI_ATLAS_SIZE * TRI_UI_ATLAS_SIZE }, .label = "trident-ui-font" });
    tri__free(pixels);
    ui.atlasView = sg_make_view(&(sg_view_desc){ .texture.image = ui.atlas });
    ui.sampler = sg_make_sampler(&(sg_sampler_desc){
        .min_filter = SG_FILTER_LINEAR, .mag_filter = SG_FILTER_LINEAR,
        .wrap_u = SG_WRAP_CLAMP_TO_EDGE, .wrap_v = SG_WRAP_CLAMP_TO_EDGE, .label = "trident-ui-sampler" });
    ui.shader = sg_make_shader(ui_shader_desc(sg_query_backend()));
    ui.vbuf = sg_make_buffer(&(sg_buffer_desc){
        .size = sizeof(TriUiVertex) * 6 * TRI_UI_MAX_QUADS, .usage = { .vertex_buffer = true, .write_transient = true }, .label = "trident-ui-vertices" });
    ui.verts = (TriUiVertex*)tri__alloc(sizeof(TriUiVertex) * 6 * TRI_UI_MAX_QUADS);
    ui.ready = true;
    return true;
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                     */
/* -------------------------------------------------------------------------- */

static float tri__ui_dpi(void) { return sapp_isvalid() ? sapp_dpi_scale() : 1.0f; }

static void tri__ui_quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                         uint32_t rgb, float alpha, float kind, float radius) {
    if (!tri__ui_setup() || ui.vertCount + 6 > 6 * TRI_UI_MAX_QUADS) return;
    float s = tri__ui_dpi();
    float r = ((rgb >> 16) & 255) / 255.0f, g = ((rgb >> 8) & 255) / 255.0f, b = (rgb & 255) / 255.0f;
    float hw = (x1 - x0) * 0.5f * s, hh = (y1 - y0) * 0.5f * s;
    /* rects grow by a pixel so the anti-aliased edge isn't clipped */
    float grow = kind < 0.5f ? 1.0f : 0.0f;
    float X0 = x0 * s - grow, Y0 = y0 * s - grow, X1 = x1 * s + grow, Y1 = y1 * s + grow;
    float cx = (X0 + X1) * 0.5f, cy = (Y0 + Y1) * 0.5f;
    float rad = fminf(radius * s, fminf(hw, hh));
    TriUiVertex c[4] = {
        { X0, Y0, u0, v0, r, g, b, alpha, X0 - cx, Y0 - cy, 0, 0, kind, rad, hw, hh },
        { X1, Y0, u1, v0, r, g, b, alpha, X1 - cx, Y0 - cy, 0, 0, kind, rad, hw, hh },
        { X1, Y1, u1, v1, r, g, b, alpha, X1 - cx, Y1 - cy, 0, 0, kind, rad, hw, hh },
        { X0, Y1, u0, v1, r, g, b, alpha, X0 - cx, Y1 - cy, 0, 0, kind, rad, hw, hh },
    };
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) ui.verts[ui.vertCount++] = c[order[i]];
}

void tri_ui_rect(float x, float y, float width, float height, float radius, uint32_t rgb, float alpha) {
    if (width <= 0 || height <= 0) return;
    tri__ui_quad(x, y, x + width, y + height, 0, 0, 0, 0, rgb, alpha, 0, radius);
}

static const TriUiGlyph* tri__ui_glyph(unsigned char c) {
    if (c < TRI_UI_FIRST_CHAR || c >= TRI_UI_FIRST_CHAR + TRI_UI_CHAR_COUNT) c = '?';
    return &ui.glyphs[c - TRI_UI_FIRST_CHAR];
}

float tri_ui_text_width(float size, const char* text) {
    if (!text || !tri__ui_setup()) return 0;
    float scale = size / TRI_UI_BAKE_PX, width = 0;
    for (const unsigned char* p = (const unsigned char*)text; *p; p++) {
        width += tri__ui_glyph(*p)->advance;
        if (p[1]) width += stbtt_GetCodepointKernAdvance(&ui.font, p[0], p[1]) * ui.bakeScale;
    }
    return width * scale;
}

void tri_ui_text(float x, float y, float size, uint32_t rgb, float alpha, const char* text) {
    if (!text || !tri__ui_setup()) return;
    float scale = size / TRI_UI_BAKE_PX;
    float baseline = y + ui.ascent * scale;   /* y is the top of the line */
    float pen = x;
    for (const unsigned char* p = (const unsigned char*)text; *p; p++) {
        const TriUiGlyph* g = tri__ui_glyph(*p);
        if (g->w > 0) {
            float x0 = pen + g->xoff * scale, y0 = baseline + g->yoff * scale;
            tri__ui_quad(x0, y0, x0 + g->w * scale, y0 + g->h * scale, g->u0, g->v0, g->u1, g->v1, rgb, alpha, 1, 0);
        }
        pen += g->advance * scale;
        if (p[1]) pen += stbtt_GetCodepointKernAdvance(&ui.font, p[0], p[1]) * ui.bakeScale * scale;
    }
}

void tri_ui_text_aligned(float x, float y, float width, float size, TriUiAlign align, uint32_t rgb, float alpha,
                         const char* text) {
    float w = tri_ui_text_width(size, text);
    float ox = align == TRI_UI_ALIGN_CENTER ? (width - w) * 0.5f : (align == TRI_UI_ALIGN_RIGHT ? width - w : 0);
    tri_ui_text(x + ox, y, size, rgb, alpha, text);
}

float tri_ui_line_height(float size) {
    if (!tri__ui_setup()) return size * 1.25f;
    return (ui.ascent - ui.descent + ui.lineGap) * size / TRI_UI_BAKE_PX;
}

/* -------------------------------------------------------------------------- */
/* Widgets                                                                     */
/* -------------------------------------------------------------------------- */

static uint32_t tri__ui_id(const char* label, float x, float y) {
    uint32_t h = 2166136261u;
    for (const char* p = label ? label : ""; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    h = (h ^ (uint32_t)(int)x) * 16777619u;
    return ((h ^ (uint32_t)(int)y) * 16777619u) | 1u;
}

static bool tri__ui_interactive(void) { return !tri_document_pointer_locked(); }

static bool tri__ui_inside(float x, float y, float w, float h) {
    return ui.mouseX >= x && ui.mouseX < x + w && ui.mouseY >= y && ui.mouseY < y + h;
}

static void tri__ui_note_rect(float x, float y, float w, float h) {
    int cur = ui.frame & 1;
    if (ui.rectCount[cur] < TRI_UI_MAX_WIDGETS) {
        float* r = ui.rects[cur][ui.rectCount[cur]++];
        r[0] = x; r[1] = y; r[2] = w; r[3] = h;
    }
}

bool tri_ui_hovered(float x, float y, float width, float height) {
    return tri__ui_interactive() && tri__ui_inside(x, y, width, height);
}

/* Press inside, release inside: a click. Returns hover / active state through the pointers. */
static bool tri__ui_behavior(uint32_t id, float x, float y, float w, float h, bool* hover, bool* held) {
    tri__ui_note_rect(x, y, w, h);
    bool over = tri_ui_hovered(x, y, w, h);
    if (over) ui.hot = id;
    if (over && ui.pressed) ui.active = id;
    bool clicked = false;
    if (ui.active == id && ui.released) {
        clicked = over;
        ui.active = 0;
    }
    *hover = over;
    *held = ui.active == id && ui.mouseDown;
    return clicked;
}

bool tri_ui_button(const char* label, float x, float y, float width, float height) {
    bool hover, held;
    bool clicked = tri__ui_behavior(tri__ui_id(label, x, y), x, y, width, height, &hover, &held);
    uint32_t bg = held ? 0xe8e4da : (hover ? 0xffffff : 0x2c343d);
    uint32_t fg = (held || hover) ? 0x111417 : 0xf2efe8;
    tri_ui_rect(x, y, width, height, height * 0.5f, bg, hover || held ? 0.95f : 0.72f);
    float size = height * 0.42f;
    tri_ui_text_aligned(x, y + (height - tri_ui_line_height(size)) * 0.5f, width, size, TRI_UI_ALIGN_CENTER, fg, 1, label);
    return clicked;
}

bool tri_ui_toggle(const char* label, bool* value, float x, float y, float width, float height) {
    bool hover, held;
    bool clicked = tri__ui_behavior(tri__ui_id(label, x, y), x, y, width, height, &hover, &held);
    if (clicked && value) *value = !*value;
    bool on = value && *value;
    if (hover) tri_ui_rect(x, y, width, height, 8, 0xffffff, 0.08f);
    float size = height * 0.42f;
    tri_ui_text(x + 12, y + (height - tri_ui_line_height(size)) * 0.5f, size, 0xf2efe8, 1, label);
    /* switch on the right */
    float sh = height * 0.5f, sw = sh * 1.8f, sx = x + width - sw - 12, sy = y + (height - sh) * 0.5f;
    tri_ui_rect(sx, sy, sw, sh, sh * 0.5f, on ? 0x6fd3c2 : 0x4a5058, 1);
    float knob = sh - 4;
    tri_ui_rect(on ? sx + sw - knob - 2 : sx + 2, sy + 2, knob, knob, knob * 0.5f, 0xffffff, 1);
    return clicked;
}

bool tri_ui_slider(const char* label, float* value, float min, float max, float x, float y, float width, float height) {
    bool hover, held;
    uint32_t id = tri__ui_id(label, x, y);
    tri__ui_behavior(id, x, y, width, height, &hover, &held);
    float size = height * 0.42f;
    float trackX = x + width * 0.45f, trackW = width * 0.55f - 12;
    bool changed = false;
    if (held && value && max > min) {
        float t = (ui.mouseX - trackX) / trackW;
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
        float v = min + t * (max - min);
        changed = v != *value;
        *value = v;
    }
    if (hover) tri_ui_rect(x, y, width, height, 8, 0xffffff, 0.08f);
    tri_ui_text(x + 12, y + (height - tri_ui_line_height(size)) * 0.5f, size, 0xf2efe8, 1, label);
    float t = value && max > min ? (*value - min) / (max - min) : 0;
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    float ty = y + height * 0.5f - 2;
    tri_ui_rect(trackX, ty, trackW, 4, 2, 0x4a5058, 1);
    tri_ui_rect(trackX, ty, trackW * t, 4, 2, 0x6fd3c2, 1);
    float knob = height * 0.45f;
    tri_ui_rect(trackX + trackW * t - knob * 0.5f, y + (height - knob) * 0.5f, knob, knob, knob * 0.5f, 0xffffff, 1);
    return changed;
}

bool tri_ui_wants_pointer(void) {
    if (!tri__ui_interactive()) return false;
    if (ui.active) return true;
    int prev = (ui.frame & 1) ^ 1, cur = ui.frame & 1;
    for (int k = 0; k < 2; k++) {
        int b = k == 0 ? cur : prev;
        for (int i = 0; i < ui.rectCount[b]; i++) {
            const float* r = ui.rects[b][i];
            if (tri__ui_inside(r[0], r[1], r[2], r[3])) return true;
        }
    }
    return false;
}

/* -------------------------------------------------------------------------- */
/* Hooks for the app and renderer                                              */
/* -------------------------------------------------------------------------- */

void tri__ui_on_event(const TriEvent* ev) {
    switch (ev->type) {
    case TRI_EVENT_POINTER_MOVE:
        ui.mouseX = ev->clientX;
        ui.mouseY = ev->clientY;
        break;
    case TRI_EVENT_POINTER_DOWN:
        if (ev->button != 0) break;
        ui.mouseX = ev->clientX;
        ui.mouseY = ev->clientY;
        ui.mouseDown = true;
        ui.pressed = true;
        break;
    case TRI_EVENT_POINTER_UP:
        if (ev->button != 0) break;
        ui.mouseX = ev->clientX;
        ui.mouseY = ev->clientY;
        ui.mouseDown = false;
        ui.released = true;
        break;
    default:
        break;
    }
}

bool tri__ui_pending(void) { return ui.vertCount > 0; }

/* Draws this frame's widgets into the open screen pass, then resets for the next frame. */
void tri__ui_render(int colorFormat, int depthFormat, int sampleCount, int width, int height) {
    if (ui.vertCount > 0 && ui.ready) {
        if (!ui.pip.id || ui.pipFormat.color != colorFormat || ui.pipFormat.depth != depthFormat || ui.pipFormat.samples != sampleCount) {
            if (ui.pip.id) sg_destroy_pipeline(ui.pip);
            sg_pipeline_desc desc = { 0 };
            desc.shader = ui.shader;
            desc.layout.attrs[ATTR_ui_position].format = SG_VERTEXFORMAT_FLOAT2;
            desc.layout.attrs[ATTR_ui_texcoord].format = SG_VERTEXFORMAT_FLOAT2;
            desc.layout.attrs[ATTR_ui_color0].format = SG_VERTEXFORMAT_FLOAT4;
            desc.layout.attrs[ATTR_ui_params].format = SG_VERTEXFORMAT_FLOAT4;
            desc.layout.attrs[ATTR_ui_shape].format = SG_VERTEXFORMAT_FLOAT4;
            desc.colors[0].pixel_format = (sg_pixel_format)colorFormat;
            desc.colors[0].blend = (sg_blend_state){
                .enabled = true,
                .src_factor_rgb = SG_BLENDFACTOR_ONE, .dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .src_factor_alpha = SG_BLENDFACTOR_ONE, .dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            };
            desc.depth.pixel_format = (sg_pixel_format)depthFormat;
            desc.depth.compare = SG_COMPAREFUNC_ALWAYS;
            desc.sample_count = sampleCount;
            desc.label = "trident-ui";
            ui.pip = sg_make_pipeline(&desc);
            ui.pipFormat.color = colorFormat;
            ui.pipFormat.depth = depthFormat;
            ui.pipFormat.samples = sampleCount;
        }
        sg_write_buffer_transient(&(sg_write_buffer_desc){
            .src.data = { ui.verts, sizeof(TriUiVertex) * (size_t)ui.vertCount }, .dst.buffer = ui.vbuf });
        sg_apply_viewport(0, 0, width, height, true);
        sg_apply_scissor_rect(0, 0, width, height, true);
        sg_apply_pipeline(ui.pip);
        sg_bindings bind = { 0 };
        bind.vertex_buffers[0] = ui.vbuf;
        bind.views[VIEW_fontAtlas] = ui.atlasView;
        bind.samplers[SMP_fontSampler] = ui.sampler;
        sg_apply_bindings(&bind);
        ui_vs_params_t vs = { .viewport = { 2.0f / (float)width, 2.0f / (float)height, 0, 0 } };
        sg_apply_uniforms(UB_ui_vs_params, &SG_RANGE(vs));
        ui_fs_params_t fs = { .sdf = { TRI_UI_ONEDGE / 255.0f, 0, 0, 0 } };
        sg_apply_uniforms(UB_ui_fs_params, &SG_RANGE(fs));
        sg_draw(0, ui.vertCount, 1);
    }
    tri__ui_end_frame();
}

/* Called once per frame whether or not anything was drawn. */
void tri__ui_end_frame(void) {
    ui.vertCount = 0;
    ui.pressed = ui.released = false;
    if (!ui.mouseDown) ui.active = 0;
    ui.hot = 0;
    ui.frame++;
    ui.rectCount[ui.frame & 1] = 0;
}
