/* tri_auto_exposure.c -- AutoExposurePass, a trident addon (three.js has no WebGL auto
   exposure). Written from first principles:
     1. meter: the HDR input is reduced to a 128x128 grid of log2 luminance (16 taps per
        texel, center weighted), then averaged down 128 -> 32 -> 8 -> 2 -> 1 on the GPU;
     2. adapt: a 1x1 float target moves toward the metered average in log2 space with
        separate speeds for brightening and darkening (exponential smoothing in time);
     3. apply: the image is scaled so the adapted average lands on `key` (middle grey).
   Nothing is read back to the CPU. Shaders: src/shaders/materials/auto_exposure.glsl. */
#include "tri_internal.h"
#include "shaders/materials/auto_exposure.glsl.h"
#include <math.h>
#include <string.h>

#define TRI_AE_LEVELS 5
static const int tri__ae_sizes[TRI_AE_LEVELS] = { 128, 32, 8, 2, 1 };

typedef struct TriAutoExposureState {
    TriShaderMaterial* luminance;
    TriShaderMaterial* downsample;
    TriShaderMaterial* adapt;
    TriShaderMaterial* apply;
    TriFullScreenQuad* quad;
    TriRenderTarget*   levels[TRI_AE_LEVELS];
    TriRenderTarget*   adapted[2];
    int                current;
    bool               primed;
    double             lastTime;
} TriAutoExposureState;

static void tri__ae_draw(TriAutoExposureState* s, TriRenderer* renderer, TriShaderMaterial* m, TriRenderTarget* target) {
    s->quad->mesh->material = (TriMaterial*)m;
    tri_renderer_set_render_target(renderer, target);
    tri_full_screen_quad_render(s->quad, renderer);
}

/* steps 1 and 2: meter `input`, adapt; returns the 1x1 target holding the adapted log2 average */
static TriTexture* tri__ae_meter(TriAutoExposurePass* p, TriRenderer* renderer, TriTexture* input, double deltaTime) {
    TriAutoExposureState* s = p->_state;
    /* time step: the renderer's effect chain passes no delta, so measure it */
    double now = tri_performance_now();
    float dt = deltaTime > 0 ? (float)deltaTime : (s->primed ? (float)((now - s->lastTime) / 1000.0) : 0.0f);
    if (dt < 0) dt = 0;
    if (dt > 0.25f) dt = 0.25f;
    s->lastTime = now;

    /* 1. meter */
    tri_shader_material_set_texture(s->luminance, "tDiffuse", input);
    tri_shader_material_set_float(s->luminance, "centerWeight", p->centerWeight);
    tri__ae_draw(s, renderer, s->luminance, s->levels[0]);
    for (int i = 1; i < TRI_AE_LEVELS; i++) {
        float src = (float)tri__ae_sizes[i - 1];
        tri_shader_material_set_texture(s->downsample, "tDiffuse", s->levels[i - 1]->texture);
        tri_shader_material_set_vec2(s->downsample, "texelSize", tri_vec2(1.0f / src, 1.0f / src));
        tri__ae_draw(s, renderer, s->downsample, s->levels[i]);
    }

    /* 2. adapt */
    int prev = s->current, next = 1 - s->current;
    tri_shader_material_set_texture(s->adapt, "tAverage", s->levels[TRI_AE_LEVELS - 1]->texture);
    tri_shader_material_set_texture(s->adapt, "tPrevious", s->adapted[prev]->texture);
    tri_shader_material_set_float(s->adapt, "deltaTime", dt);
    tri_shader_material_set_float(s->adapt, "speedUp", p->speedUp);
    tri_shader_material_set_float(s->adapt, "speedDown", p->speedDown);
    tri_shader_material_set_float(s->adapt, "minLogLuminance", log2f(fmaxf(p->minLuminance, 1e-6f)));
    tri_shader_material_set_float(s->adapt, "maxLogLuminance", log2f(fmaxf(p->maxLuminance, 1e-6f)));
    tri_shader_material_set_float(s->adapt, "reset", (!s->primed || p->reset) ? 1.0f : 0.0f);
    tri__ae_draw(s, renderer, s->adapt, s->adapted[next]);
    s->current = next;
    s->primed = true;
    p->reset = false;
    return s->adapted[next]->texture;
}

TriTexture* tri_auto_exposure_pass_meter(TriAutoExposurePass* p, TriRenderer* renderer, TriTexture* input, double deltaTime) {
    TriRenderTarget* oldTarget = tri_renderer_get_render_target(renderer);
    bool oldAutoClear = renderer->autoClear;
    renderer->autoClear = false;
    TriTexture* t = tri__ae_meter(p, renderer, input, deltaTime);
    renderer->autoClear = oldAutoClear;
    tri_renderer_set_render_target(renderer, oldTarget);
    return t;
}

static void tri__ae_render(TriPass* pass, TriRenderer* renderer, TriRenderTarget* writeBuffer, TriRenderTarget* readBuffer,
                           double deltaTime, bool maskActive) {
    (void)maskActive;
    TriAutoExposurePass* p = (TriAutoExposurePass*)pass;
    TriAutoExposureState* s = p->_state;
    bool oldAutoClear = renderer->autoClear;
    renderer->autoClear = false;
    TriTexture* adapted = tri__ae_meter(p, renderer, readBuffer->texture, deltaTime);

    /* 3. apply */
    tri_shader_material_set_texture(s->apply, "tDiffuse", readBuffer->texture);
    tri_shader_material_set_texture(s->apply, "tAdapted", adapted);
    tri_shader_material_set_float(s->apply, "key", p->key);
    tri_shader_material_set_float(s->apply, "compensation", p->compensation);
    s->quad->mesh->material = (TriMaterial*)s->apply;
    tri_renderer_set_render_target(renderer, p->renderToScreen ? NULL : writeBuffer);
    if (p->clear && !p->renderToScreen) tri_renderer_clear(renderer);
    tri_full_screen_quad_render(s->quad, renderer);
    renderer->autoClear = oldAutoClear;
}

static void tri__ae_dispose(TriPass* pass) {
    TriAutoExposurePass* p = (TriAutoExposurePass*)pass;
    TriAutoExposureState* s = p->_state;
    tri_material_dispose(s->luminance);
    tri_material_dispose(s->downsample);
    tri_material_dispose(s->adapt);
    tri_material_dispose(s->apply);
    tri_full_screen_quad_dispose(s->quad);
    for (int i = 0; i < TRI_AE_LEVELS; i++) tri_render_target_dispose(s->levels[i]);
    tri_render_target_dispose(s->adapted[0]);
    tri_render_target_dispose(s->adapted[1]);
    tri__free(s);
    tri__free(p);
}

static const TriPassMethods tri__ae_methods = { tri__ae_render, NULL, tri__ae_dispose };

static TriShaderMaterial* tri__ae_material(const TriShaderSource* src) {
    TriShaderMaterial* m = tri_shader_material_new(src);
    m->toneMapped = false;
    m->depthTest = false;
    m->depthWrite = false;
    return m;
}

TriAutoExposurePass* tri_auto_exposure_pass_new(void) {
    TriAutoExposurePass* p = (TriAutoExposurePass*)tri__alloc(sizeof(TriAutoExposurePass));
    p->enabled = true;
    p->needsSwap = true;
    p->methods = &tri__ae_methods;
    p->key = 0.18f;
    p->compensation = 0;
    p->minLuminance = 0.01f;
    p->maxLuminance = 64;
    p->speedUp = 2.5f;
    p->speedDown = 1.0f;
    p->centerWeight = 0.5f;

    TriAutoExposureState* s = (TriAutoExposureState*)tri__alloc(sizeof(TriAutoExposureState));
    p->_state = s;
    s->luminance = tri__ae_material(&tri_shader_ae_luminance);
    s->downsample = tri__ae_material(&tri_shader_ae_downsample);
    s->adapt = tri__ae_material(&tri_shader_ae_adapt);
    s->apply = tri__ae_material(&tri_shader_ae_apply);
    s->quad = tri_full_screen_quad_new(s->apply);
    TriRenderTargetOptions o = { 0 };
    o.type = TRI_HALF_FLOAT_TYPE;
    o.noDepthBuffer = true;
    for (int i = 0; i < TRI_AE_LEVELS; i++) s->levels[i] = tri_render_target_new(tri__ae_sizes[i], tri__ae_sizes[i], &o);
    TriRenderTargetOptions f = { 0 };
    f.type = TRI_FLOAT_TYPE;
    f.noDepthBuffer = true;
    f.minFilter = f.magFilter = TRI_NEAREST_FILTER;
    s->adapted[0] = tri_render_target_new(1, 1, &f);
    s->adapted[1] = tri_render_target_new(1, 1, &f);
    return p;
}
