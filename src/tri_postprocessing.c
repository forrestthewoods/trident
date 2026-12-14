/* tri_postprocessing.c -- EffectComposer, Pass / FullScreenQuad, RenderPass, ShaderPass,
   UnrealBloomPass and OutputPass, ported from three.js examples/jsm/postprocessing
   (MIT License, Copyright 2010-2026 three.js authors). The shaders are in
   src/shaders/materials/postprocessing.glsl. */
#include "tri_internal.h"
#include "shaders/materials/postprocessing.glsl.h"
#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* FullScreenQuad                                                             */
/* ------------------------------------------------------------------------- */

/* the OrthographicCamera( - 1, 1, 1, - 1, 0, 1 ) and FullscreenTriangleGeometry shared by every quad */
static TriOrthographicCamera* tri__fs_camera;
static TriBufferGeometry* tri__fs_geometry;
static int tri__fs_users;

TriFullScreenQuad* tri_full_screen_quad_new(void* material) {
    if (!tri__fs_geometry) {
        static const float position[9] = { -1, 3, 0, -1, -1, 0, 3, -1, 0 };
        static const float uv[6] = { 0, 2, 0, 0, 2, 0 };
        tri__fs_geometry = tri_buffer_geometry_new();
        tri_buffer_geometry_set_attribute(tri__fs_geometry, "position", tri_buffer_attribute_new(position, 3, 3));
        tri_buffer_geometry_set_attribute(tri__fs_geometry, "uv", tri_buffer_attribute_new(uv, 3, 2));
        tri__fs_camera = tri_orthographic_camera_new(-1, 1, 1, -1, 0, 1);
    }
    tri__fs_users++;
    TriFullScreenQuad* q = (TriFullScreenQuad*)tri__alloc(sizeof(TriFullScreenQuad));
    q->mesh = tri_mesh_new(tri__fs_geometry, material);
    q->mesh->frustumCulled = false;
    return q;
}

void tri_full_screen_quad_render(TriFullScreenQuad* q, TriRenderer* renderer) {
    tri_renderer_render(renderer, q->mesh, tri__fs_camera);
}

void tri_full_screen_quad_dispose(TriFullScreenQuad* q) {
    if (!q) return;
    tri_object3d_free(q->mesh);
    tri__free(q);
    if (--tri__fs_users == 0) {
        tri_buffer_geometry_dispose(tri__fs_geometry);
        tri_object3d_free(tri__fs_camera);
        tri__fs_geometry = NULL;
        tri__fs_camera = NULL;
    }
}

/* ------------------------------------------------------------------------- */
/* Pass                                                                       */
/* ------------------------------------------------------------------------- */

static void tri__pass_init(TriPass* p, const TriPassMethods* methods) {
    p->enabled = true;
    p->needsSwap = true;
    p->clear = false;
    p->renderToScreen = false;
    p->methods = methods;
}

void tri_pass_set_size(void* pass, int width, int height) {
    TriPass* p = (TriPass*)pass;
    if (p && p->methods && p->methods->setSize) p->methods->setSize(p, width, height);
}

void tri_pass_render(void* pass, TriRenderer* renderer, TriRenderTarget* writeBuffer, TriRenderTarget* readBuffer, double deltaTime, bool maskActive) {
    TriPass* p = (TriPass*)pass;
    if (p && p->methods && p->methods->render) p->methods->render(p, renderer, writeBuffer, readBuffer, deltaTime, maskActive);
}

void tri_pass_dispose(void* pass) {
    TriPass* p = (TriPass*)pass;
    if (!p) return;
    if (p->methods && p->methods->dispose) p->methods->dispose(p);
    else tri__free(p);
}

/* ------------------------------------------------------------------------- */
/* RenderPass                                                                 */
/* ------------------------------------------------------------------------- */

static void tri__render_pass_render(TriPass* pass, TriRenderer* renderer, TriRenderTarget* writeBuffer, TriRenderTarget* readBuffer,
                                    double deltaTime, bool maskActive) {
    (void)writeBuffer; (void)deltaTime; (void)maskActive;
    TriRenderPass* p = (TriRenderPass*)pass;
    bool oldAutoClear = renderer->autoClear;
    renderer->autoClear = false;
    TriColor oldClearColor = tri_renderer_get_clear_color(renderer);
    float oldClearAlpha = tri_renderer_get_clear_alpha(renderer);
    if (p->hasClearColor) tri_renderer_set_clear_color_value(renderer, p->clearColor, oldClearAlpha);
    if (p->clearAlpha >= 0) tri_renderer_set_clear_alpha(renderer, p->clearAlpha);
    if (p->clearDepth) tri_renderer_clear_depth(renderer);
    tri_renderer_set_render_target(renderer, p->renderToScreen ? NULL : readBuffer);
    if (p->clear) tri_renderer_clear(renderer);
    tri_renderer_render(renderer, p->scene, p->camera);
    if (p->hasClearColor) tri_renderer_set_clear_color_value(renderer, oldClearColor, tri_renderer_get_clear_alpha(renderer));
    if (p->clearAlpha >= 0) tri_renderer_set_clear_alpha(renderer, oldClearAlpha);
    renderer->autoClear = oldAutoClear;
}

static const TriPassMethods tri__render_pass_methods = { tri__render_pass_render, NULL, NULL };
const TriPassMethods* tri__render_pass_vtable(void) { return &tri__render_pass_methods; }

TriRenderPass* tri_render_pass_new(void* scene, void* camera) {
    TriRenderPass* p = (TriRenderPass*)tri__alloc(sizeof(TriRenderPass));
    tri__pass_init((TriPass*)p, &tri__render_pass_methods);
    p->scene = scene;
    p->camera = camera;
    p->clearAlpha = -1;
    p->clear = true;
    p->clearDepth = false;
    p->needsSwap = false;
    return p;
}

/* ------------------------------------------------------------------------- */
/* ShaderPass                                                                 */
/* ------------------------------------------------------------------------- */

static void tri__shader_pass_render(TriPass* pass, TriRenderer* renderer, TriRenderTarget* writeBuffer, TriRenderTarget* readBuffer,
                                    double deltaTime, bool maskActive) {
    (void)deltaTime; (void)maskActive;
    TriShaderPass* p = (TriShaderPass*)pass;
    if (p->textureID[0]) tri_shader_material_set_texture(p->material, p->textureID, readBuffer->texture);
    p->_fsQuad->mesh->material = (TriMaterial*)p->material;
    if (p->renderToScreen) {
        tri_renderer_set_render_target(renderer, NULL);
        tri_full_screen_quad_render(p->_fsQuad, renderer);
    } else {
        tri_renderer_set_render_target(renderer, writeBuffer);
        if (p->clear) tri_renderer_clear(renderer);
        tri_full_screen_quad_render(p->_fsQuad, renderer);
    }
}

static void tri__shader_pass_dispose(TriPass* pass) {
    TriShaderPass* p = (TriShaderPass*)pass;
    tri_material_dispose(p->material);
    tri_full_screen_quad_dispose(p->_fsQuad);
    tri__free(p);
}

static const TriPassMethods tri__shader_pass_methods = { tri__shader_pass_render, NULL, tri__shader_pass_dispose };

TriShaderPass* tri_shader_pass_new(TriShaderMaterial* material, const char* textureID) {
    TriShaderPass* p = (TriShaderPass*)tri__alloc(sizeof(TriShaderPass));
    tri__pass_init((TriPass*)p, &tri__shader_pass_methods);
    p->material = material;
    snprintf(p->textureID, sizeof(p->textureID), "%s", textureID ? textureID : "tDiffuse");
    p->_fsQuad = tri_full_screen_quad_new(material);
    return p;
}

TriShaderMaterial* tri_copy_shader_material_new(void) {
    TriShaderMaterial* m = tri_shader_material_new(&tri_shader_copy);
    tri_shader_material_set_float(m, "opacity", 1.0f);
    return m;
}

/* ------------------------------------------------------------------------- */
/* UnrealBloomPass                                                            */
/* ------------------------------------------------------------------------- */

typedef struct TriUnrealBloomState {
    TriRenderTarget*   renderTargetBright;
    TriRenderTarget*   renderTargetsHorizontal[5];
    TriRenderTarget*   renderTargetsVertical[5];
    TriShaderMaterial* materialHighPassFilter;
    TriShaderMaterial* separableBlurMaterials[5];
    TriShaderMaterial* compositeMaterial;
    TriShaderMaterial* blendMaterial;
    TriMeshBasicMaterial* basic;
    TriFullScreenQuad* fsQuad;
} TriUnrealBloomState;

static int tri__round(double v) { return (int)floor(v + 0.5); }  /* Math.round */

static TriShaderMaterial* tri__separable_blur_material(int kernelRadius) {
    double coefficients[32];
    double sigma = kernelRadius / 3.0;
    for (int i = 0; i < kernelRadius; i++) coefficients[i] = 0.39894 * exp(-0.5 * i * i / (sigma * sigma)) / sigma;
    float offsets[11 * 4], weights[11 * 4];
    memset(offsets, 0, sizeof(offsets));
    memset(weights, 0, sizeof(weights));
    int pairs = 0;
    for (int i = 1; i < kernelRadius; i += 2) {
        double wa = coefficients[i];
        double wb = (i + 1 < kernelRadius) ? coefficients[i + 1] : 0;
        double w = wa + wb;
        offsets[pairs * 4] = (float)((i * wa + (i + 1) * wb) / w);
        weights[pairs * 4] = (float)w;
        pairs++;
    }
    TriShaderMaterial* m = tri_shader_material_new(&tri_shader_separable_blur);
    tri_shader_material_set_vec2(m, "invSize", tri_vec2(0.5f, 0.5f));
    tri_shader_material_set_vec2(m, "direction", tri_vec2(0.5f, 0.5f));
    tri_shader_material_set_float(m, "centerWeight", (float)coefficients[0]);
    tri_shader_material_set_float(m, "kernelPairs", (float)pairs);
    tri_shader_material_set_array(m, "gaussianOffsets", 0, 11, offsets);
    tri_shader_material_set_array(m, "gaussianWeights", 0, 11, weights);
    return m;
}

static void tri__bloom_set_size(TriPass* pass, int width, int height) {
    TriUnrealBloomPass* p = (TriUnrealBloomPass*)pass;
    TriUnrealBloomState* s = p->_state;
    int resx = tri__round(width / 2.0), resy = tri__round(height / 2.0);
    tri_render_target_set_size(s->renderTargetBright, resx, resy);
    for (int i = 0; i < p->nMips; i++) {
        tri_render_target_set_size(s->renderTargetsHorizontal[i], resx, resy);
        tri_render_target_set_size(s->renderTargetsVertical[i], resx, resy);
        tri_shader_material_set_vec2(s->separableBlurMaterials[i], "invSize", tri_vec2(1.0f / resx, 1.0f / resy));
        resx = tri__round(resx / 2.0);
        resy = tri__round(resy / 2.0);
    }
}

static void tri__bloom_render(TriPass* pass, TriRenderer* renderer, TriRenderTarget* writeBuffer, TriRenderTarget* readBuffer,
                              double deltaTime, bool maskActive) {
    (void)writeBuffer; (void)deltaTime; (void)maskActive;
    TriUnrealBloomPass* p = (TriUnrealBloomPass*)pass;
    TriUnrealBloomState* s = p->_state;
    TriColor oldClearColor = tri_renderer_get_clear_color(renderer);
    float oldClearAlpha = tri_renderer_get_clear_alpha(renderer);
    bool oldAutoClear = renderer->autoClear;
    renderer->autoClear = false;
    tri_renderer_set_clear_color_value(renderer, p->clearColor, 0);

    if (p->renderToScreen) {
        s->fsQuad->mesh->material = (TriMaterial*)s->basic;
        s->basic->map = readBuffer->texture;
        tri_renderer_set_render_target(renderer, NULL);
        tri_renderer_clear(renderer);
        tri_full_screen_quad_render(s->fsQuad, renderer);
    }

    /* 1. Extract bright areas */
    tri_shader_material_set_texture(s->materialHighPassFilter, "tDiffuse", readBuffer->texture);
    tri_shader_material_set_float(s->materialHighPassFilter, "luminosityThreshold", p->threshold);
    s->fsQuad->mesh->material = (TriMaterial*)s->materialHighPassFilter;
    tri_renderer_set_render_target(renderer, s->renderTargetBright);
    tri_renderer_clear(renderer);
    tri_full_screen_quad_render(s->fsQuad, renderer);

    /* 2. Blur all the mips progressively */
    TriRenderTarget* inputRenderTarget = s->renderTargetBright;
    for (int i = 0; i < p->nMips; i++) {
        TriShaderMaterial* blur = s->separableBlurMaterials[i];
        s->fsQuad->mesh->material = (TriMaterial*)blur;
        tri_shader_material_set_texture(blur, "colorTexture", inputRenderTarget->texture);
        tri_shader_material_set_vec2(blur, "direction", tri_vec2(1, 0));
        tri_renderer_set_render_target(renderer, s->renderTargetsHorizontal[i]);
        tri_renderer_clear(renderer);
        tri_full_screen_quad_render(s->fsQuad, renderer);

        tri_shader_material_set_texture(blur, "colorTexture", s->renderTargetsHorizontal[i]->texture);
        tri_shader_material_set_vec2(blur, "direction", tri_vec2(0, 1));
        tri_renderer_set_render_target(renderer, s->renderTargetsVertical[i]);
        tri_renderer_clear(renderer);
        tri_full_screen_quad_render(s->fsQuad, renderer);
        inputRenderTarget = s->renderTargetsVertical[i];
    }

    /* 3. Composite all the mips */
    s->fsQuad->mesh->material = (TriMaterial*)s->compositeMaterial;
    tri_shader_material_set_float(s->compositeMaterial, "bloomStrength", p->strength);
    tri_shader_material_set_float(s->compositeMaterial, "bloomRadius", p->radius);
    float tints[5 * 4];
    for (int i = 0; i < 5; i++) {
        tints[i * 4] = p->bloomTintColors[i].x;
        tints[i * 4 + 1] = p->bloomTintColors[i].y;
        tints[i * 4 + 2] = p->bloomTintColors[i].z;
        tints[i * 4 + 3] = 0;
    }
    tri_shader_material_set_array(s->compositeMaterial, "bloomTintColors", 0, 5, tints);
    tri_renderer_set_render_target(renderer, s->renderTargetsHorizontal[0]);
    tri_renderer_clear(renderer);
    tri_full_screen_quad_render(s->fsQuad, renderer);

    /* Blend it additively over the input texture */
    s->fsQuad->mesh->material = (TriMaterial*)s->blendMaterial;
    tri_shader_material_set_texture(s->blendMaterial, "tDiffuse", s->renderTargetsHorizontal[0]->texture);
    tri_renderer_set_render_target(renderer, p->renderToScreen ? NULL : readBuffer);
    tri_full_screen_quad_render(s->fsQuad, renderer);

    tri_renderer_set_clear_color_value(renderer, oldClearColor, oldClearAlpha);
    renderer->autoClear = oldAutoClear;
}

static void tri__bloom_dispose(TriPass* pass) {
    TriUnrealBloomPass* p = (TriUnrealBloomPass*)pass;
    TriUnrealBloomState* s = p->_state;
    for (int i = 0; i < p->nMips; i++) {
        tri_render_target_dispose(s->renderTargetsHorizontal[i]);
        tri_render_target_dispose(s->renderTargetsVertical[i]);
        tri_material_dispose(s->separableBlurMaterials[i]);
    }
    tri_render_target_dispose(s->renderTargetBright);
    tri_material_dispose(s->materialHighPassFilter);
    tri_material_dispose(s->compositeMaterial);
    tri_material_dispose(s->blendMaterial);
    tri_material_dispose(s->basic);
    tri_full_screen_quad_dispose(s->fsQuad);
    tri__free(s);
    tri__free(p);
}

static const TriPassMethods tri__bloom_methods = { tri__bloom_render, tri__bloom_set_size, tri__bloom_dispose };

TriUnrealBloomPass* tri_unreal_bloom_pass_new(TriVector2 resolution, float strength, float radius, float threshold) {
    TriUnrealBloomPass* p = (TriUnrealBloomPass*)tri__alloc(sizeof(TriUnrealBloomPass));
    TriUnrealBloomState* s = (TriUnrealBloomState*)tri__alloc(sizeof(TriUnrealBloomState));
    tri__pass_init((TriPass*)p, &tri__bloom_methods);
    p->_state = s;
    p->strength = strength;
    p->radius = radius;
    p->threshold = threshold;
    p->resolution = (resolution.x > 0 && resolution.y > 0) ? resolution : tri_vec2(256, 256);
    p->clearColor = tri_color_rgb(0, 0, 0);
    p->needsSwap = false;
    p->nMips = 5;

    TriRenderTargetOptions opts = { 0 };
    opts.type = TRI_HALF_FLOAT_TYPE;
    opts.noDepthBuffer = true;
    int resx = tri__round(p->resolution.x / 2.0), resy = tri__round(p->resolution.y / 2.0);
    s->renderTargetBright = tri_render_target_new(resx, resy, &opts);
    snprintf(s->renderTargetBright->texture->name, sizeof(s->renderTargetBright->texture->name), "UnrealBloomPass.bright");
    for (int i = 0; i < p->nMips; i++) {
        s->renderTargetsHorizontal[i] = tri_render_target_new(resx, resy, &opts);
        snprintf(s->renderTargetsHorizontal[i]->texture->name, sizeof(s->renderTargetsHorizontal[i]->texture->name), "UnrealBloomPass.h%d", i);
        s->renderTargetsVertical[i] = tri_render_target_new(resx, resy, &opts);
        snprintf(s->renderTargetsVertical[i]->texture->name, sizeof(s->renderTargetsVertical[i]->texture->name), "UnrealBloomPass.v%d", i);
        resx = tri__round(resx / 2.0);
        resy = tri__round(resy / 2.0);
    }

    /* luminosity high pass material */
    s->materialHighPassFilter = tri_shader_material_new(&tri_shader_luminosity_high_pass);
    tri_shader_material_set_float(s->materialHighPassFilter, "luminosityThreshold", threshold);
    tri_shader_material_set_float(s->materialHighPassFilter, "smoothWidth", 0.01f);
    tri_shader_material_set_color(s->materialHighPassFilter, "defaultColor", tri_color_hex(0x000000));
    tri_shader_material_set_float(s->materialHighPassFilter, "defaultOpacity", 0.0f);

    /* gaussian blur materials */
    static const int kernelSizeArray[5] = { 6, 10, 14, 18, 22 };
    resx = tri__round(p->resolution.x / 2.0);
    resy = tri__round(p->resolution.y / 2.0);
    for (int i = 0; i < p->nMips; i++) {
        s->separableBlurMaterials[i] = tri__separable_blur_material(kernelSizeArray[i]);
        tri_shader_material_set_vec2(s->separableBlurMaterials[i], "invSize", tri_vec2(1.0f / resx, 1.0f / resy));
        resx = tri__round(resx / 2.0);
        resy = tri__round(resy / 2.0);
    }

    /* composite material */
    s->compositeMaterial = tri_shader_material_new(&tri_shader_bloom_composite);
    for (int i = 0; i < 5; i++) {
        char name[32];
        snprintf(name, sizeof(name), "blurTexture%d", i + 1);
        tri_shader_material_set_texture(s->compositeMaterial, name, s->renderTargetsVertical[i]->texture);
    }
    tri_shader_material_set_float(s->compositeMaterial, "bloomStrength", strength);
    tri_shader_material_set_float(s->compositeMaterial, "bloomRadius", 0.1f);
    const float bloomFactors[5 * 4] = { 1.0f, 0, 0, 0, 0.8f, 0, 0, 0, 0.6f, 0, 0, 0, 0.4f, 0, 0, 0, 0.2f, 0, 0, 0 };
    tri_shader_material_set_array(s->compositeMaterial, "bloomFactors", 0, 5, bloomFactors);
    for (int i = 0; i < 5; i++) p->bloomTintColors[i] = tri_vec3(1, 1, 1);

    /* blend material (CopyShader, additive, premultiplied) */
    s->blendMaterial = tri_copy_shader_material_new();
    s->blendMaterial->premultipliedAlpha = true;
    s->blendMaterial->blending = TRI_ADDITIVE_BLENDING;
    s->blendMaterial->depthTest = false;
    s->blendMaterial->depthWrite = false;
    s->blendMaterial->transparent = true;

    s->basic = tri_mesh_basic_material_new();
    s->fsQuad = tri_full_screen_quad_new(NULL);
    return p;
}

/* ------------------------------------------------------------------------- */
/* OutputPass                                                                 */
/* ------------------------------------------------------------------------- */

static void tri__output_pass_render(TriPass* pass, TriRenderer* renderer, TriRenderTarget* writeBuffer, TriRenderTarget* readBuffer,
                                    double deltaTime, bool maskActive) {
    (void)deltaTime; (void)maskActive;
    TriOutputPass* p = (TriOutputPass*)pass;
    tri_shader_material_set_texture(p->material, "tDiffuse", readBuffer->texture);
    tri_shader_material_set_float(p->material, "toneMappingExposure", renderer->toneMappingExposure);
    tri_shader_material_set_float(p->material, "toneMappingType", tri__tone_mapping_id(renderer->toneMapping));
    tri_shader_material_set_float(p->material, "srgbTransfer", renderer->outputColorSpace == TRI_SRGB_COLOR_SPACE ? 1.0f : 0.0f);
    if (p->renderToScreen) {
        tri_renderer_set_render_target(renderer, NULL);
        tri_full_screen_quad_render(p->_fsQuad, renderer);
    } else {
        tri_renderer_set_render_target(renderer, writeBuffer);
        if (p->clear) tri_renderer_clear(renderer);
        tri_full_screen_quad_render(p->_fsQuad, renderer);
    }
}

static void tri__output_pass_dispose(TriPass* pass) {
    TriOutputPass* p = (TriOutputPass*)pass;
    tri_material_dispose(p->material);
    tri_full_screen_quad_dispose(p->_fsQuad);
    tri__free(p);
}

static const TriPassMethods tri__output_pass_methods = { tri__output_pass_render, NULL, tri__output_pass_dispose };

const TriPassMethods* tri__output_pass_vtable(void) { return &tri__output_pass_methods; }

TriOutputPass* tri_output_pass_new(void) {
    TriOutputPass* p = (TriOutputPass*)tri__alloc(sizeof(TriOutputPass));
    tri__pass_init((TriPass*)p, &tri__output_pass_methods);
    p->material = tri_shader_material_new(&tri_shader_output);
    /* RawShaderMaterial: the shader does its own tone mapping and color space conversion */
    p->material->toneMapped = false;
    tri_shader_material_set_float(p->material, "toneMappingExposure", 1);
    p->_fsQuad = tri_full_screen_quad_new(p->material);
    return p;
}

/* ------------------------------------------------------------------------- */
/* EffectComposer                                                             */
/* ------------------------------------------------------------------------- */

TriEffectComposer* tri_effect_composer_new(TriRenderer* renderer, TriRenderTarget* renderTarget) {
    TriEffectComposer* c = (TriEffectComposer*)tri__alloc(sizeof(TriEffectComposer));
    c->renderer = renderer;
    c->_pixelRatio = tri_renderer_get_pixel_ratio(renderer);
    if (!renderTarget) {
        tri_renderer_get_size(renderer, &c->_width, &c->_height);
        memset(&c->_options, 0, sizeof(c->_options));
        c->_options.type = TRI_HALF_FLOAT_TYPE;
        renderTarget = tri_render_target_new(tri__round(c->_width * c->_pixelRatio), tri__round(c->_height * c->_pixelRatio), &c->_options);
        snprintf(renderTarget->texture->name, sizeof(renderTarget->texture->name), "EffectComposer.rt1");
    } else {
        c->_width = renderTarget->width;
        c->_height = renderTarget->height;
        c->_options = renderTarget->options;
    }
    c->renderTarget1 = renderTarget;
    c->renderTarget2 = tri_render_target_new(renderTarget->width, renderTarget->height, &c->_options);
    snprintf(c->renderTarget2->texture->name, sizeof(c->renderTarget2->texture->name), "EffectComposer.rt2");
    c->writeBuffer = c->renderTarget1;
    c->readBuffer = c->renderTarget2;
    c->renderToScreen = true;
    return c;
}

void tri_effect_composer_swap_buffers(TriEffectComposer* c) {
    TriRenderTarget* tmp = c->readBuffer;
    c->readBuffer = c->writeBuffer;
    c->writeBuffer = tmp;
}

void tri_effect_composer_insert_pass(TriEffectComposer* c, void* pass, int index) {
    if (c->passCount == c->_passCapacity) {
        int cap = c->_passCapacity ? c->_passCapacity * 2 : 8;
        TriPass** n = (TriPass**)tri__alloc(sizeof(TriPass*) * (size_t)cap);
        if (c->passes) memcpy(n, c->passes, sizeof(TriPass*) * (size_t)c->passCount);
        tri__free(c->passes);
        c->passes = n;
        c->_passCapacity = cap;
    }
    if (index < 0) index = 0;
    if (index > c->passCount) index = c->passCount;
    memmove(&c->passes[index + 1], &c->passes[index], sizeof(TriPass*) * (size_t)(c->passCount - index));
    c->passes[index] = (TriPass*)pass;
    c->passCount++;
    tri_pass_set_size(pass, tri__round(c->_width * c->_pixelRatio), tri__round(c->_height * c->_pixelRatio));
}

void tri_effect_composer_add_pass(TriEffectComposer* c, void* pass) { tri_effect_composer_insert_pass(c, pass, c->passCount); }

void tri_effect_composer_remove_pass(TriEffectComposer* c, void* pass) {
    for (int i = 0; i < c->passCount; i++) {
        if (c->passes[i] == pass) {
            memmove(&c->passes[i], &c->passes[i + 1], sizeof(TriPass*) * (size_t)(c->passCount - i - 1));
            c->passCount--;
            return;
        }
    }
}

bool tri_effect_composer_is_last_enabled_pass(const TriEffectComposer* c, int passIndex) {
    for (int i = passIndex + 1; i < c->passCount; i++)
        if (c->passes[i]->enabled) return false;
    return true;
}

void tri_effect_composer_render(TriEffectComposer* c, double deltaTime) {
    TriRenderTarget* currentRenderTarget = tri_renderer_get_render_target(c->renderer);
    for (int i = 0; i < c->passCount; i++) {
        TriPass* pass = c->passes[i];
        if (!pass->enabled) continue;
        pass->renderToScreen = c->renderToScreen && tri_effect_composer_is_last_enabled_pass(c, i);
        tri_pass_render(pass, c->renderer, c->writeBuffer, c->readBuffer, deltaTime, false);
        if (pass->needsSwap) tri_effect_composer_swap_buffers(c);
    }
    tri_renderer_set_render_target(c->renderer, currentRenderTarget);
}

void tri_effect_composer_set_size(TriEffectComposer* c, int width, int height) {
    c->_width = width;
    c->_height = height;
    int w = tri__round(width * c->_pixelRatio), h = tri__round(height * c->_pixelRatio);
    tri_render_target_set_size(c->renderTarget1, w, h);
    tri_render_target_set_size(c->renderTarget2, w, h);
    for (int i = 0; i < c->passCount; i++) tri_pass_set_size(c->passes[i], w, h);
}

void tri_effect_composer_set_pixel_ratio(TriEffectComposer* c, float pixelRatio) {
    c->_pixelRatio = pixelRatio;
    tri_effect_composer_set_size(c, c->_width, c->_height);
}

void tri_effect_composer_dispose(TriEffectComposer* c) {
    if (!c) return;
    tri_render_target_dispose(c->renderTarget1);
    tri_render_target_dispose(c->renderTarget2);
    tri__free(c->passes);
    tri__free(c);
}
