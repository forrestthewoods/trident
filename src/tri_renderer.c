/* tri_renderer.c -- the renderer (three.js WebGLRenderer equivalent).
   sokol_gfx is an implementation detail and never appears in the public API.

   Overview
   - One precompiled program per (material type x vertex variant), see shaders/tri_shaders.glsl.
     Optional features are uniform switches, so there is no runtime shader compilation.
   - GPU objects (buffers, images, views, samplers) are created lazily from the CPU-side
     objects and refreshed when their `needsUpdate` flag bumps the version.
   - Passes: sokol passes can't nest, so the renderer keeps track of the open pass and
     switches between the screen, render targets and shadow maps as three.js code
     calls render() / setRenderTarget() / clear(). */
#include "tri_internal.h"
#include "tri_sokol_config.h"
#include "sokol_gfx.h"
#include "sokol_app.h"
#include "sokol_glue.h"
#include "shaders/tri_shaders.glsl.h"
#include "shaders/materials/clear_depth.glsl.h"
#include "shaders/materials/environment.glsl.h"
#include "shaders/materials/vsm.glsl.h"
#include "tri_dfg_lut.h"

/* -------------------------------------------------------------------------- */
/* Constants and state                                                         */
/* -------------------------------------------------------------------------- */

enum { TRI_KIND_BASIC, TRI_KIND_LAMBERT, TRI_KIND_PHONG, TRI_KIND_STANDARD, TRI_KIND_NORMAL, TRI_KIND_DEPTH, TRI_KIND_COUNT };
enum { TRI_VARIANT_STD, TRI_VARIANT_INST, TRI_VARIANT_SKIN, TRI_VARIANT_COUNT };
#define TRI_PROGRAM_COUNT (TRI_KIND_COUNT * TRI_VARIANT_COUNT)
#define TRI_PROGRAM_BACKGROUND TRI_PROGRAM_COUNT

#define TRI_MAX_PIPELINES 256
#define TRI_MAX_SAMPLERS 32
#define TRI_MAX_DIR_LIGHTS 4
#define TRI_MAX_POINT_LIGHTS 4
#define TRI_MAX_SPOT_LIGHTS 4
#define TRI_MAX_SHADOWS 2
#define TRI_MAX_CUSTOM_PROGRAMS 64
#define TRI_MAX_TARGET_MIPS 16

typedef const sg_shader_desc* (*TriShaderDescFn)(sg_backend);

static const TriShaderDescFn tri__shader_descs[TRI_KIND_COUNT][TRI_VARIANT_COUNT] = {
    { basic_std_shader_desc, basic_inst_shader_desc, basic_skin_shader_desc },
    { lambert_std_shader_desc, lambert_inst_shader_desc, lambert_skin_shader_desc },
    { phong_std_shader_desc, phong_inst_shader_desc, phong_skin_shader_desc },
    { standard_std_shader_desc, standard_inst_shader_desc, standard_skin_shader_desc },
    { normal_std_shader_desc, normal_inst_shader_desc, normal_skin_shader_desc },
    { depth_std_shader_desc, depth_inst_shader_desc, depth_skin_shader_desc },
};

typedef struct TriProgram {
    sg_shader shader;
    const sg_shader_desc* desc;
} TriProgram;

/* Everything that selects a sokol pipeline object. Zero-initialised before filling,
   so it can be compared with memcmp. */
typedef struct TriPipelineKey {
    const TriShaderSource* custom; /* ShaderMaterial program, or NULL */
    uint8_t attrFormat[8];  /* ShaderMaterial: sg_vertex_format per attribute slot */
    uint8_t instanceMask;   /* ShaderMaterial: per-instance attribute slots */
    uint8_t program;
    uint8_t cull;          /* sg_cull_mode */
    uint8_t blending;      /* 0 none, 1 normal, 2 additive */
    uint8_t depthCompare;  /* sg_compare_func */
    uint8_t depthWrite;
    uint8_t colorWrite;
    uint8_t indexType;     /* sg_index_type */
    uint8_t colorItemSize; /* 3 or 4 */
    uint8_t colorFormat;   /* sg_pixel_format of the pass (NONE for depth-only) */
    uint8_t depthFormat;
    uint8_t sampleCount;
    uint8_t colorCount;
    uint8_t primitive;     /* sg_primitive_type */
    uint8_t flipY;         /* render-target pass on a backend with a top-left origin */
} TriPipelineKey;

typedef struct TriRenderItem {
    TriMesh*     mesh;
    TriMaterial* material;
    int          kind;
    float        z;
    int          renderOrder;
    int          order;
} TriRenderItem;

typedef struct TriShadowLight {
    TriLight*       light;
    TriLightShadow* shadow;
} TriShadowLight;

typedef struct TriPassInfo {
    sg_pixel_format colorFormat;
    sg_pixel_format depthFormat;
    int             sampleCount;
    int             colorCount;
    int             width, height;
    bool            isScreen;
    bool            flipY;  /* see tri__begin_pass */
} TriPassInfo;

typedef struct TriRendererInternal {
    TriRendererParameters params;
    int      width, height;
    float    pixelRatio;
    TriColor clearColor; /* linear */
    float    clearAlpha;
    char     title[128];

    TriAnimationCallback loop;
    void*                loopUser;

    bool       gfxReady;
    struct { void (*fn)(void*); void* user; } deferred[TRI_MAX_DEFERRED];
    int        deferredCount;
    TriProgram programs[TRI_PROGRAM_COUNT + 1];
    int        programCount;
    struct { TriPipelineKey key; sg_pipeline pipeline; } pipelines[TRI_MAX_PIPELINES];
    struct { const TriShaderSource* source; sg_shader shader; } customPrograms[TRI_MAX_CUSTOM_PROGRAMS];
    int        customProgramCount;
    int        pipelineCount;
    struct { uint32_t key; sg_sampler sampler; } samplers[TRI_MAX_SAMPLERS];
    int        samplerCount;

    sg_buffer  zeroBuffer;
    size_t     zeroBufferSize;
    sg_buffer  fullscreenBuffer;

    /* fallback resources for unused bind slots */
    sg_image   whiteImage, cubeImage, depthImage, dfgImage, boneImage;
    sg_view    whiteView, cubeView, depthView, dfgView, boneView;
    sg_image   probeImage;          /* 1x1x1 fallback for the probe grid atlas */
    sg_view    probeView;
    TriLightProbeGrid* probeGrid;   /* the grid lighting this render (highest priority) */
    sg_sampler linearSampler, nearestSampler, shadowSampler, shadowSamplerNearest;
    bool       topLeftOrigin; /* D3D11 / Metal: render targets are flipped to the GL layout */

    /* pass state */
    TriRenderTarget* currentTarget;  /* setRenderTarget */
    int              currentFace, currentMip;
    int              openPass;       /* 0 none, 1 screen, 2 target */
    TriRenderTarget* openTarget;
    int              openFace, openMip;
    TriPassInfo      pass;
    bool             screenPassDone; /* a swapchain pass happened this frame */
    uint64_t         renderCount;    /* render() calls (three.js info.render.frame) */
    bool             viewportSet, scissorSet, scissorTest;
    int              viewport[4], scissor[4];

    /* per-render state */
    TriRenderItem* opaque;
    int            opaqueCount, opaqueCap;
    TriRenderItem* transparent;
    int            transparentCount, transparentCap;
    int            itemOrder;
    TriShadowLight shadowLights[TRI_MAX_SHADOWS];
    int            shadowCount;
    fs_lights_t    lights;          /* with shadows */
    fs_lights_t    lightsNoShadow;  /* for meshes with receiveShadow = false */
    int            dirCount, pointCount, spotCount;

    TriRenderInfo info;

    /* scene.background as a cube (WebGLBackground's boxMesh) */
    TriBufferGeometry* bgGeometry;
    TriShaderMaterial* bgMaterial;
    TriMesh*           bgMesh;
    /* VSMShadowMap blur (WebGLShadowMap's fullScreenMesh and shadowMaterialVertical/Horizontal) */
    TriBufferGeometry* vsmGeometry;
    TriShaderMaterial* vsmVertical;
    TriShaderMaterial* vsmHorizontal;
    TriMesh*           vsmMesh;
    /* WebGLOutput (outputBufferType HALF_FLOAT / FLOAT) */
    TriRenderTarget* outScene;
    TriRenderTarget *outA, *outB;
    struct TriOutputPass* outPass;
    TriPass**        effects;
    int              effectCount;
    bool             compositing;
    TriToneMapping   savedToneMapping;
} TriRendererInternal;

static TriRenderer* tri__renderer; /* only one renderer is supported */
#define TRI_R(r) ((r)->_internal)

/* -------------------------------------------------------------------------- */
/* Creation and settings                                                       */
/* -------------------------------------------------------------------------- */

TriRenderer* tri_renderer_new(const TriRendererParameters* params) {
    if (tri__renderer) {
        TRI_LOG_ERROR("tri_renderer_new: only one renderer is supported");
        return tri__renderer;
    }
    TriRenderer* r = (TriRenderer*)tri__alloc(sizeof(TriRenderer));
    TriRendererInternal* in = (TriRendererInternal*)tri__alloc(sizeof(TriRendererInternal));
    r->_internal = in;
    r->toneMapping = TRI_NO_TONE_MAPPING;
    r->toneMappingExposure = 1;
    r->outputColorSpace = TRI_SRGB_COLOR_SPACE;
    r->autoClear = true;
    r->shadowMap.enabled = false;
    r->shadowMap.type = TRI_PCF_SHADOW_MAP;
    r->shadowMap.autoUpdate = true;
    r->shadowMap.needsUpdate = false;
    if (params) in->params = *params;
    in->width = 1280;
    in->height = 720;
    in->pixelRatio = 1;
    in->clearColor = tri_color_rgb(0, 0, 0);
    in->clearAlpha = 1; /* opaque canvas */
    snprintf(in->title, sizeof(in->title), "trident");
    tri__renderer = r;
    return r;
}

void tri_renderer_set_size(TriRenderer* r, int width, int height) {
    if (tri__app_running()) return; /* the window/canvas owns its size once running */
    TRI_R(r)->width = width;
    TRI_R(r)->height = height;
}

void tri_renderer_get_size(TriRenderer* r, int* width, int* height) {
    if (tri__app_running()) {
        if (width) *width = tri_window_inner_width();
        if (height) *height = tri_window_inner_height();
    } else {
        if (width) *width = TRI_R(r)->width;
        if (height) *height = TRI_R(r)->height;
    }
}

void tri_renderer_set_pixel_ratio(TriRenderer* r, float ratio) { TRI_R(r)->pixelRatio = ratio; }
float tri_renderer_get_pixel_ratio(TriRenderer* r) { return tri__app_running() ? sapp_dpi_scale() : TRI_R(r)->pixelRatio; }

void tri_renderer_set_clear_color(TriRenderer* r, uint32_t hex, float alpha) {
    TRI_R(r)->clearColor = tri_color_hex(hex);
    TRI_R(r)->clearAlpha = alpha;
}

void tri_renderer_set_clear_color_value(TriRenderer* r, TriColor color, float alpha) {
    TRI_R(r)->clearColor = color;
    TRI_R(r)->clearAlpha = alpha;
}
TriColor tri_renderer_get_clear_color(TriRenderer* r) { return TRI_R(r)->clearColor; }
float tri_renderer_get_clear_alpha(TriRenderer* r) { return TRI_R(r)->clearAlpha; }
void tri_renderer_set_clear_alpha(TriRenderer* r, float alpha) { TRI_R(r)->clearAlpha = alpha; }

void tri_renderer_set_title(TriRenderer* r, const char* title) {
    snprintf(TRI_R(r)->title, sizeof(TRI_R(r)->title), "%s", title ? title : "");
}

TriRenderInfo tri_renderer_info(TriRenderer* r) { return TRI_R(r)->info; }

void tri_renderer_set_render_target(TriRenderer* r, TriRenderTarget* target) {
    TRI_R(r)->currentTarget = target;
    TRI_R(r)->currentFace = 0;
    TRI_R(r)->currentMip = 0;
    TRI_R(r)->viewportSet = false; /* three.js resets the viewport to the target's */
    TRI_R(r)->scissorSet = false;
}

TriRenderTarget* tri_renderer_get_render_target(TriRenderer* r) { return TRI_R(r)->currentTarget; }

void tri_renderer_set_render_target_face(TriRenderer* r, TriRenderTarget* target, int face, int mip) {
    tri_renderer_set_render_target(r, target);
    TRI_R(r)->currentFace = target ? face : 0;
    TRI_R(r)->currentMip = target ? mip : 0;
}
int tri_renderer_get_active_cube_face(TriRenderer* r) { return TRI_R(r)->currentFace; }
int tri_renderer_get_active_mipmap_level(TriRenderer* r) { return TRI_R(r)->currentMip; }

void tri_renderer_set_viewport(TriRenderer* r, int x, int y, int width, int height) {
    TriRendererInternal* in = TRI_R(r);
    in->viewportSet = true;
    in->viewport[0] = x; in->viewport[1] = y; in->viewport[2] = width; in->viewport[3] = height;
}

void tri_renderer_set_scissor(TriRenderer* r, int x, int y, int width, int height) {
    TriRendererInternal* in = TRI_R(r);
    in->scissorSet = true;
    in->scissor[0] = x; in->scissor[1] = y; in->scissor[2] = width; in->scissor[3] = height;
}

void tri_renderer_set_scissor_test(TriRenderer* r, bool enabled) { TRI_R(r)->scissorTest = enabled; }

/* -------------------------------------------------------------------------- */
/* Programs, samplers, fallback resources                                      */
/* -------------------------------------------------------------------------- */

static TriProgram* tri__program(TriRendererInternal* in, int index) {
    TriProgram* p = &in->programs[index];
    if (!p->shader.id) {
        sg_backend backend = sg_query_backend();
        if (index == TRI_PROGRAM_BACKGROUND) p->desc = background_shader_desc(backend);
        else p->desc = tri__shader_descs[index / TRI_VARIANT_COUNT][index % TRI_VARIANT_COUNT](backend);
        p->shader = sg_make_shader(p->desc);
        in->programCount++;
    }
    return p;
}

static sg_filter tri__sg_filter(TriTextureFilter f) {
    switch (f) {
    case TRI_NEAREST_FILTER:
    case TRI_NEAREST_MIPMAP_NEAREST_FILTER:
    case TRI_NEAREST_MIPMAP_LINEAR_FILTER: return SG_FILTER_NEAREST;
    default: return SG_FILTER_LINEAR;
    }
}

static bool tri__is_mipmap_filter(TriTextureFilter f) {
    return f == TRI_NEAREST_MIPMAP_NEAREST_FILTER || f == TRI_NEAREST_MIPMAP_LINEAR_FILTER ||
           f == TRI_LINEAR_MIPMAP_NEAREST_FILTER || f == TRI_LINEAR_MIPMAP_LINEAR_FILTER;
}

static sg_wrap tri__sg_wrap(TriWrapping w) {
    switch (w) {
    case TRI_REPEAT_WRAPPING: return SG_WRAP_REPEAT;
    case TRI_MIRRORED_REPEAT_WRAPPING: return SG_WRAP_MIRRORED_REPEAT;
    default: return SG_WRAP_CLAMP_TO_EDGE;
    }
}

/* key: min(4) mag(4) wrapS(4) wrapT(4) aniso(8) mips(1) compare(1) */
static sg_sampler tri__sampler(TriRendererInternal* in, TriTextureFilter minF, TriTextureFilter magF,
                               TriWrapping ws, TriWrapping wt, int anisotropy, bool mips) {
    uint32_t key = (uint32_t)(minF - 1000) | ((uint32_t)(magF - 1000) << 4) | ((uint32_t)(ws - 1000) << 8) |
                   ((uint32_t)(wt - 1000) << 12) | ((uint32_t)(anisotropy & 0xff) << 16) | ((mips ? 1u : 0u) << 24);
    for (int i = 0; i < in->samplerCount; i++)
        if (in->samplers[i].key == key) return in->samplers[i].sampler;
    sg_sampler_desc d = { 0 };
    d.min_filter = tri__sg_filter(minF);
    d.mag_filter = tri__sg_filter(magF);
    if (mips && tri__is_mipmap_filter(minF)) {
        d.mipmap_filter = (minF == TRI_NEAREST_MIPMAP_NEAREST_FILTER || minF == TRI_LINEAR_MIPMAP_NEAREST_FILTER) ? SG_FILTER_NEAREST : SG_FILTER_LINEAR;
    } else {
        d.mipmap_filter = SG_FILTER_NEAREST;
        d.max_lod = 0.25f; /* no mipmaps: stay on level 0 */
    }
    d.wrap_u = tri__sg_wrap(ws);
    d.wrap_v = tri__sg_wrap(wt);
    d.wrap_w = SG_WRAP_CLAMP_TO_EDGE;
    d.max_anisotropy = (uint32_t)(anisotropy > 1 ? anisotropy : 1);
    if (d.max_anisotropy > 1 && (d.min_filter != SG_FILTER_LINEAR || d.mag_filter != SG_FILTER_LINEAR || d.mipmap_filter != SG_FILTER_LINEAR))
        d.max_anisotropy = 1;
    d.label = "trident-sampler";
    sg_sampler s = sg_make_sampler(&d);
    if (in->samplerCount < TRI_MAX_SAMPLERS) {
        in->samplers[in->samplerCount].key = key;
        in->samplers[in->samplerCount].sampler = s;
        in->samplerCount++;
    }
    return s;
}

static sg_view tri__make_texture_view(sg_image img) {
    sg_view_desc d = { 0 };
    d.texture.image = img;
    return sg_make_view(&d);
}

static void tri__gfx_init(void) {
    TriRendererInternal* in = TRI_R(tri__renderer);

    /* fallbacks */
    uint32_t white = 0xffffffffu;
    in->whiteImage = sg_make_image(&(sg_image_desc){ .width = 1, .height = 1, .pixel_format = SG_PIXELFORMAT_RGBA8,
                                                     .data = { &white, 4 }, .label = "trident-white" });
    in->whiteView = tri__make_texture_view(in->whiteImage);
    uint32_t black6[6] = { 0 };
    in->cubeImage = sg_make_image(&(sg_image_desc){ .type = SG_IMAGETYPE_CUBE, .width = 1, .height = 1, .num_slices = 6,
                                                    .pixel_format = SG_PIXELFORMAT_RGBA8, .data = { black6, sizeof(black6) },
                                                    .label = "trident-cube" });
    in->cubeView = tri__make_texture_view(in->cubeImage);
    in->depthImage = sg_make_image(&(sg_image_desc){ .usage.depth_stencil_attachment = true, .width = 1, .height = 1,
                                                     .pixel_format = SG_PIXELFORMAT_DEPTH, .sample_count = 1,
                                                     .label = "trident-depth-fallback" });
    in->depthView = tri__make_texture_view(in->depthImage);
    float bone[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    in->boneImage = sg_make_image(&(sg_image_desc){ .width = 4, .height = 1, .pixel_format = SG_PIXELFORMAT_RGBA32F,
                                                    .data = { bone, sizeof(bone) }, .label = "trident-bones" });
    in->boneView = tri__make_texture_view(in->boneImage);
    in->dfgImage = sg_make_image(&(sg_image_desc){ .width = 16, .height = 16, .pixel_format = SG_PIXELFORMAT_RG16F,
                                                   .data = { tri__dfg_lut, sizeof(tri__dfg_lut) }, .label = "trident-dfg-lut" });
    in->dfgView = tri__make_texture_view(in->dfgImage);
    uint32_t black = 0;
    in->probeImage = sg_make_image(&(sg_image_desc){ .type = SG_IMAGETYPE_3D, .width = 1, .height = 1, .num_slices = 1,
                                                     .pixel_format = SG_PIXELFORMAT_RGBA8, .data = { &black, 4 },
                                                     .label = "trident-probe-fallback" });
    in->probeView = tri__make_texture_view(in->probeImage);

    in->linearSampler = tri__sampler(in, TRI_LINEAR_FILTER, TRI_LINEAR_FILTER, TRI_CLAMP_TO_EDGE_WRAPPING, TRI_CLAMP_TO_EDGE_WRAPPING, 1, false);
    in->nearestSampler = tri__sampler(in, TRI_NEAREST_FILTER, TRI_NEAREST_FILTER, TRI_CLAMP_TO_EDGE_WRAPPING, TRI_CLAMP_TO_EDGE_WRAPPING, 1, false);
    in->shadowSampler = sg_make_sampler(&(sg_sampler_desc){
        .min_filter = SG_FILTER_LINEAR, .mag_filter = SG_FILTER_LINEAR,
        .wrap_u = SG_WRAP_CLAMP_TO_EDGE, .wrap_v = SG_WRAP_CLAMP_TO_EDGE,
        .compare = SG_COMPAREFUNC_LESS_EQUAL, .label = "trident-shadow-sampler" });
    /* BasicShadowMap: one unfiltered depth comparison */
    in->shadowSamplerNearest = sg_make_sampler(&(sg_sampler_desc){
        .min_filter = SG_FILTER_NEAREST, .mag_filter = SG_FILTER_NEAREST,
        .wrap_u = SG_WRAP_CLAMP_TO_EDGE, .wrap_v = SG_WRAP_CLAMP_TO_EDGE,
        .compare = SG_COMPAREFUNC_LESS_EQUAL, .label = "trident-shadow-sampler-nearest" });
    sg_backend backend = sg_query_backend();
    in->topLeftOrigin = !(backend == SG_BACKEND_GLCORE || backend == SG_BACKEND_GLES3);

    /* fullscreen triangle for backgrounds */
    float tri[9] = { -1, -1, 0, 3, -1, 0, -1, 3, 0 };
    in->fullscreenBuffer = sg_make_buffer(&(sg_buffer_desc){ .data = SG_RANGE(tri), .label = "trident-fullscreen" });
    in->gfxReady = true;
}

/* -------------------------------------------------------------------------- */
/* Buffers                                                                     */
/* -------------------------------------------------------------------------- */

void tri__renderer_release_attribute(TriBufferAttribute* attr) {
    if (attr && attr->_gpuBuffer && tri__renderer && TRI_R(tri__renderer)->gfxReady) {
        sg_destroy_buffer((sg_buffer){ attr->_gpuBuffer });
    }
    if (attr) attr->_gpuBuffer = 0;
}

static size_t tri__attr_bytes(const TriBufferAttribute* a) {
    size_t elem = (size_t)tri_array_type_bytes(a->arrayType);
    return elem * (size_t)a->count * (size_t)a->itemSize;
}

/* sokol vertex format for an attribute, 0 if the GPU can't read it directly */
static uint8_t tri__vertex_format(const TriBufferAttribute* a) {
    int n = a->itemSize;
    switch (a->arrayType) {
    case TRI_FLOAT32: return (uint8_t)(n == 1 ? SG_VERTEXFORMAT_FLOAT : n == 2 ? SG_VERTEXFORMAT_FLOAT2 : n == 3 ? SG_VERTEXFORMAT_FLOAT3 : n == 4 ? SG_VERTEXFORMAT_FLOAT4 : 0);
    case TRI_INT8:    return (uint8_t)(n == 4 ? (a->normalized ? SG_VERTEXFORMAT_BYTE4N : SG_VERTEXFORMAT_BYTE4) : 0);
    case TRI_UINT8:   return (uint8_t)(n == 4 ? (a->normalized ? SG_VERTEXFORMAT_UBYTE4N : SG_VERTEXFORMAT_UBYTE4) : 0);
    case TRI_INT16:   return (uint8_t)(n == 2 ? (a->normalized ? SG_VERTEXFORMAT_SHORT2N : SG_VERTEXFORMAT_SHORT2)
                                     : n == 4 ? (a->normalized ? SG_VERTEXFORMAT_SHORT4N : SG_VERTEXFORMAT_SHORT4) : 0);
    case TRI_UINT16:  return (uint8_t)(a->normalized ? (n == 2 ? SG_VERTEXFORMAT_USHORT2N : n == 4 ? SG_VERTEXFORMAT_USHORT4N : 0) : 0);
    case TRI_FLOAT16: return (uint8_t)(n == 2 ? SG_VERTEXFORMAT_HALF2 : n == 4 ? SG_VERTEXFORMAT_HALF4 : 0);
    default: return 0;
    }
}

/* Creates or refreshes the GPU copy of an attribute. Buffers are immutable;
   an update re-creates the buffer. */
static sg_buffer tri__upload_attribute(TriBufferAttribute* a, bool isIndex) {
    if (a->needsUpdate) {
        a->version++;
        a->needsUpdate = false;
    }
    if (a->_gpuBuffer && a->_gpuVersion == a->version) return (sg_buffer){ a->_gpuBuffer };
    if (a->_gpuBuffer) sg_destroy_buffer((sg_buffer){ a->_gpuBuffer });
    size_t bytes = tri__attr_bytes(a);
    sg_buffer_desc desc = { 0 };
    desc.usage.vertex_buffer = !isIndex;
    desc.usage.index_buffer = isIndex;
    desc.data.ptr = a->array;
    desc.data.size = bytes > 0 ? bytes : 4;
    desc.label = isIndex ? "trident-index" : "trident-attribute";
    sg_buffer buf = sg_make_buffer(&desc);
    a->_gpuBuffer = buf.id;
    a->_gpuVersion = a->version;
    a->_gpuSize = bytes;
    return buf;
}

/* A buffer of zeros, bound in place of missing vertex attributes. */
static sg_buffer tri__zero_buffer(TriRendererInternal* in, size_t bytes) {
    if (in->zeroBuffer.id && in->zeroBufferSize >= bytes) return in->zeroBuffer;
    if (in->zeroBuffer.id) sg_destroy_buffer(in->zeroBuffer);
    size_t size = 4096;
    while (size < bytes) size *= 2;
    void* zeros = tri__alloc(size);
    in->zeroBuffer = sg_make_buffer(&(sg_buffer_desc){ .data = { zeros, size }, .label = "trident-zeros" });
    in->zeroBufferSize = size;
    tri__free(zeros);
    return in->zeroBuffer;
}

/* -------------------------------------------------------------------------- */
/* Textures                                                                    */
/* -------------------------------------------------------------------------- */

static sg_pixel_format tri__texture_pixel_format(const TriTexture* t) {
    int ch = tri__texture_channels(t->format);
    switch (t->type) {
    case TRI_FLOAT_TYPE:
        return ch == 1 ? SG_PIXELFORMAT_R32F : (ch == 2 ? SG_PIXELFORMAT_RG32F : SG_PIXELFORMAT_RGBA32F);
    case TRI_HALF_FLOAT_TYPE:
        return ch == 1 ? SG_PIXELFORMAT_R16F : (ch == 2 ? SG_PIXELFORMAT_RG16F : SG_PIXELFORMAT_RGBA16F);
    default:
        if (ch == 1) return SG_PIXELFORMAT_R8;
        if (ch == 2) return SG_PIXELFORMAT_RG8;
        return t->colorSpace == TRI_SRGB_COLOR_SPACE ? SG_PIXELFORMAT_SRGB8A8 : SG_PIXELFORMAT_RGBA8;
    }
}

static float tri__srgb_lut[256];
static bool tri__srgb_lut_ready;

/* Next mip level, 2x2 box filter (with edge clamping for odd sizes). */
static void* tri__downsample(const TriTexture* t, const void* src, int w, int h, int nw, int nh, bool srgb) {
    int ch = tri__texture_channels(t->format);
    size_t texel = tri__texel_size(t);
    void* dst = tri__alloc(texel * (size_t)nw * (size_t)nh);
    if (srgb && !tri__srgb_lut_ready) {
        for (int i = 0; i < 256; i++) tri__srgb_lut[i] = tri_srgb_to_linear((float)i / 255.0f);
        tri__srgb_lut_ready = true;
    }
    for (int y = 0; y < nh; y++) {
        int y0 = y * 2 < h ? y * 2 : h - 1, y1 = y * 2 + 1 < h ? y * 2 + 1 : h - 1;
        for (int x = 0; x < nw; x++) {
            int x0 = x * 2 < w ? x * 2 : w - 1, x1 = x * 2 + 1 < w ? x * 2 + 1 : w - 1;
            size_t idx[4] = { (size_t)y0 * (size_t)w + (size_t)x0, (size_t)y0 * (size_t)w + (size_t)x1,
                              (size_t)y1 * (size_t)w + (size_t)x0, (size_t)y1 * (size_t)w + (size_t)x1 };
            size_t o = (size_t)y * (size_t)nw + (size_t)x;
            for (int c = 0; c < ch; c++) {
                float sum = 0;
                for (int k = 0; k < 4; k++) {
                    size_t i = idx[k] * (size_t)ch + (size_t)c;
                    if (t->type == TRI_FLOAT_TYPE) sum += ((const float*)src)[i];
                    else if (t->type == TRI_HALF_FLOAT_TYPE) sum += tri__f16_to_f32(((const uint16_t*)src)[i]);
                    else {
                        uint8_t v = ((const uint8_t*)src)[i];
                        sum += (srgb && c < 3) ? tri__srgb_lut[v] : (float)v / 255.0f;
                    }
                }
                float avg = sum * 0.25f;
                size_t oi = o * (size_t)ch + (size_t)c;
                if (t->type == TRI_FLOAT_TYPE) ((float*)dst)[oi] = avg;
                else if (t->type == TRI_HALF_FLOAT_TYPE) ((uint16_t*)dst)[oi] = tri__f32_to_f16(avg);
                else {
                    float v = (srgb && c < 3) ? tri_linear_to_srgb(avg) : avg;
                    int iv = (int)(v * 255.0f + 0.5f);
                    ((uint8_t*)dst)[oi] = (uint8_t)(iv < 0 ? 0 : (iv > 255 ? 255 : iv));
                }
            }
        }
    }
    return dst;
}

static void tri__release_texture_gpu(TriTexture* t) {
    if (!tri__renderer || !TRI_R(tri__renderer)->gfxReady) { t->_gpuImage = t->_gpuView = 0; return; }
    if (t->_gpuView) sg_destroy_view((sg_view){ t->_gpuView });
    if (t->_gpuImage) sg_destroy_image((sg_image){ t->_gpuImage });
    t->_gpuImage = t->_gpuView = 0;
}

void tri__renderer_release_skeleton(TriSkeleton* s) {
    if (!s) return;
    if (s->_gpuView) sg_destroy_view((sg_view){ s->_gpuView });
    if (s->_gpuImage) sg_destroy_image((sg_image){ s->_gpuImage });
    s->_gpuView = s->_gpuImage = 0;
}

/* skeleton.boneTexture: RGBA32F, 4 texels per bone matrix, written once per frame */
static sg_view tri__bone_view(TriRendererInternal* in, TriSkeleton* s) {
    int size = s->boneTextureSize;
    if (!s->_gpuImage) {
        sg_image img = sg_make_image(&(sg_image_desc){ .width = size, .height = size, .pixel_format = SG_PIXELFORMAT_RGBA32F,
                                                       .usage = { .write_transient = true }, .label = "trident-bone-texture" });
        s->_gpuImage = img.id;
        s->_gpuView = tri__make_texture_view(img).id;
        s->_gpuFrame = UINT64_MAX;
    }
    if (s->_gpuFrame != (uint64_t)in->info.frame) {
        /* transient: written on first use in every frame */
        sg_write_image_transient(&(sg_write_image_desc){
            .src.data = { s->boneMatrices, (size_t)size * (size_t)size * 16 },
            .dst.image = { s->_gpuImage } });
        s->_gpuFrame = (uint64_t)in->info.frame;
    }
    return (sg_view){ s->_gpuView };
}

void tri__renderer_release_texture(TriTexture* t) {
    if (t) tri__release_texture_gpu(t);
}

/* Data3DTexture: one level, no flip */
static void tri__upload_texture_3d(TriTexture* t) {
    int w = t->image.width, h = t->image.height, depth = t->image.depth > 0 ? t->image.depth : 1;
    size_t n = (size_t)w * (size_t)h * (size_t)depth;
    sg_pixel_format fmt = tri__texture_pixel_format(t);
    const void* data = t->image.data;
    size_t bytes = tri__texel_size(t) * n;
    uint16_t* half = NULL;
    if (t->type == TRI_FLOAT_TYPE && (t->minFilter != TRI_NEAREST_FILTER || t->magFilter != TRI_NEAREST_FILTER) &&
        !sg_query_pixelformat(fmt).filter) {
        size_t count = n * (size_t)tri__texture_channels(t->format);
        half = (uint16_t*)tri__alloc(count * 2);
        for (size_t i = 0; i < count; i++) half[i] = tri__f32_to_f16(((const float*)data)[i]);
        TriTexture half16 = *t;
        half16.type = TRI_HALF_FLOAT_TYPE;
        fmt = tri__texture_pixel_format(&half16);
        data = half;
        bytes = count * 2;
    }
    sg_image_desc d = { 0 };
    d.type = SG_IMAGETYPE_3D;
    d.width = w;
    d.height = h;
    d.num_slices = depth;
    d.num_mipmaps = 1;
    d.pixel_format = fmt;
    d.data.ptr = data;
    d.data.size = bytes;
    d.label = "trident-texture-3d";
    sg_image img = sg_make_image(&d);
    tri__free(half);
    t->_gpuImage = img.id;
    t->_gpuView = tri__make_texture_view(img).id;
}

static void tri__upload_texture(TriRendererInternal* in, TriTexture* t) {
    (void)in;
    tri__release_texture_gpu(t);
    if (!t->image.data || t->image.width <= 0 || t->image.height <= 0) return;
    if (t->isData3DTexture) { tri__upload_texture_3d(t); return; }
    int w = t->image.width, h = t->image.height;
    size_t texel = tri__texel_size(t);
    size_t rowBytes = texel * (size_t)w;
    sg_pixel_format fmt = tri__texture_pixel_format(t);

    /* level 0, flipped like WebGL's UNPACK_FLIP_Y */
    uint8_t* level0 = (uint8_t*)tri__alloc(rowBytes * (size_t)h);
    for (int y = 0; y < h; y++) {
        int sy = t->flipY ? h - 1 - y : y;
        memcpy(level0 + rowBytes * (size_t)y, (const uint8_t*)t->image.data + rowBytes * (size_t)sy, rowBytes);
    }

    /* 32-bit float textures can't be filtered everywhere (WebGL2 without
       OES_texture_float_linear): fall back to half floats for filtered sampling. */
    if (t->type == TRI_FLOAT_TYPE && (t->minFilter != TRI_NEAREST_FILTER || t->magFilter != TRI_NEAREST_FILTER) &&
        !sg_query_pixelformat(fmt).filter) {
        size_t n = (size_t)w * (size_t)h * (size_t)tri__texture_channels(t->format);
        uint16_t* half = (uint16_t*)tri__alloc(n * 2);
        for (size_t i = 0; i < n; i++) half[i] = tri__f32_to_f16(((float*)level0)[i]);
        tri__free(level0);
        level0 = (uint8_t*)half;
        TriTexture half16 = *t;
        half16.type = TRI_HALF_FLOAT_TYPE;
        fmt = tri__texture_pixel_format(&half16);
        texel = tri__texel_size(&half16);
    }

    int levels = 1;
    bool mips = t->generateMipmaps && tri__is_mipmap_filter(t->minFilter);
    if (mips) {
        int m = w > h ? w : h;
        while ((m >> levels) > 0 && levels < 16) levels++;
    }
    /* pack all levels into one block */
    TriTexture fmtTex = *t;
    if (fmt == SG_PIXELFORMAT_RGBA16F || fmt == SG_PIXELFORMAT_RG16F || fmt == SG_PIXELFORMAT_R16F) fmtTex.type = TRI_HALF_FLOAT_TYPE;
    size_t total = 0;
    for (int l = 0; l < levels; l++) {
        int lw = w >> l, lh = h >> l;
        if (lw < 1) lw = 1;
        if (lh < 1) lh = 1;
        total += texel * (size_t)lw * (size_t)lh;
    }
    uint8_t* block = (uint8_t*)tri__alloc(total);
    memcpy(block, level0, texel * (size_t)w * (size_t)h);
    size_t offset = texel * (size_t)w * (size_t)h;
    const void* prev = level0;
    int pw = w, ph = h;
    bool srgb = fmt == SG_PIXELFORMAT_SRGB8A8;
    void* prevOwned = NULL;
    for (int l = 1; l < levels; l++) {
        int lw = w >> l, lh = h >> l;
        if (lw < 1) lw = 1;
        if (lh < 1) lh = 1;
        void* next = tri__downsample(&fmtTex, prev, pw, ph, lw, lh, srgb);
        memcpy(block + offset, next, texel * (size_t)lw * (size_t)lh);
        offset += texel * (size_t)lw * (size_t)lh;
        if (prevOwned) tri__free(prevOwned);
        prevOwned = next;
        prev = next;
        pw = lw;
        ph = lh;
    }
    if (prevOwned) tri__free(prevOwned);
    tri__free(level0);

    sg_image_desc d = { 0 };
    d.width = w;
    d.height = h;
    d.num_mipmaps = levels;
    d.pixel_format = fmt;
    d.data.ptr = block;
    d.data.size = total;
    d.label = "trident-texture";
    sg_image img = sg_make_image(&d);
    tri__free(block);
    t->_gpuImage = img.id;
    t->_gpuView = tri__make_texture_view(img).id;
}

static void tri__ensure_render_target(TriRendererInternal* in, TriRenderTarget* rt);

/* Returns the texture view and sampler for `t`, creating or refreshing them. */
static bool tri__texture_binding(TriRendererInternal* in, TriTexture* t, sg_view* view, sg_sampler* sampler) {
    if (!t || t->_magic != TRI_MAGIC_TEXTURE) return false;
    if (t->_renderTarget) {
        tri__ensure_render_target(in, t->_renderTarget);
        if (!t->_gpuView) return false;
        *view = (sg_view){ t->_gpuView };
        if (t->_depthTexture) *sampler = in->nearestSampler;
        else *sampler = tri__sampler(in, t->minFilter, t->magFilter, t->wrapS, t->wrapT, 1,
                                     t->_renderTarget->mipmapCount > 1 && tri__is_mipmap_filter(t->minFilter));
        return true;
    }
    if (t->needsUpdate) {
        t->version++;
        t->needsUpdate = false;
    }
    if (!t->_gpuImage || t->_gpuVersion != t->version) {
        tri__upload_texture(in, t);
        t->_gpuVersion = t->version;
    }
    if (!t->_gpuView) return false;
    *view = (sg_view){ t->_gpuView };
    bool mips = t->generateMipmaps && tri__is_mipmap_filter(t->minFilter);
    *sampler = tri__sampler(in, t->minFilter, t->magFilter, t->wrapS, t->wrapT, t->anisotropy, mips);
    return true;
}

/* -------------------------------------------------------------------------- */
/* Render targets                                                              */
/* -------------------------------------------------------------------------- */

static sg_pixel_format tri__target_color_format(const TriRenderTarget* rt) {
    TriTexture tmp = *rt->texture;
    tmp.colorSpace = TRI_NO_COLOR_SPACE;
    if (tmp.type == TRI_UNSIGNED_BYTE_TYPE) return SG_PIXELFORMAT_RGBA8;
    return tri__texture_pixel_format(&tmp);
}

static void tri__release_target_gpu(TriRenderTarget* rt) {
    bool live = tri__renderer && TRI_R(tri__renderer)->gfxReady;
    for (int i = 0; i < 4; i++) {
        if (live) {
            if (rt->_colorViews[i]) sg_destroy_view((sg_view){ rt->_colorViews[i] });
            if (rt->_colorImages[i]) sg_destroy_image((sg_image){ rt->_colorImages[i] });
            if (rt->textures[i] && rt->textures[i]->_gpuView) sg_destroy_view((sg_view){ rt->textures[i]->_gpuView });
        }
        rt->_colorViews[i] = rt->_colorImages[i] = 0;
        if (rt->textures[i]) rt->textures[i]->_gpuView = rt->textures[i]->_gpuImage = 0;
    }
    if (live) {
        if (rt->_depthView) sg_destroy_view((sg_view){ rt->_depthView });
        if (rt->depthTexture && rt->depthTexture->_gpuView) sg_destroy_view((sg_view){ rt->depthTexture->_gpuView });
        if (rt->_depthImage) sg_destroy_image((sg_image){ rt->_depthImage });
    }
    rt->_depthView = rt->_depthImage = 0;
    if (rt->depthTexture) rt->depthTexture->_gpuView = rt->depthTexture->_gpuImage = 0;
    int levels = 6 * TRI_MAX_TARGET_MIPS;
    for (int i = 0; i < levels; i++) {
        if (rt->_levelViews && rt->_levelViews[i] && live) sg_destroy_view((sg_view){ rt->_levelViews[i] });
        if (rt->_scratchLevelViews && rt->_scratchLevelViews[i] && live) sg_destroy_view((sg_view){ rt->_scratchLevelViews[i] });
    }
    free(rt->_levelViews);
    free(rt->_scratchLevelViews);
    rt->_levelViews = rt->_scratchLevelViews = NULL;
    if (live && rt->_scratchView) sg_destroy_view((sg_view){ rt->_scratchView });
    if (live && rt->_scratchImage) sg_destroy_image((sg_image){ rt->_scratchImage });
    rt->_scratchView = rt->_scratchImage = 0;
    rt->_gpuWidth = rt->_gpuHeight = 0;
}

void tri__renderer_release_render_target(TriRenderTarget* rt) {
    if (!rt) return;
    if (tri__renderer && TRI_R(tri__renderer)->currentTarget == rt) TRI_R(tri__renderer)->currentTarget = NULL;
    if (tri__renderer && TRI_R(tri__renderer)->openTarget == rt) {
        if (TRI_R(tri__renderer)->openPass == 2) sg_end_pass();
        TRI_R(tri__renderer)->openPass = 0;
        TRI_R(tri__renderer)->openTarget = NULL;
    }
    tri__release_target_gpu(rt);
}

/* Color attachment view of one face / mip level of a render target (or of its scratch copy,
   used for mipmap generation). Created on first use. */
static uint32_t tri__target_level_view(TriRenderTarget* rt, bool scratch, int face, int mip) {
    uint32_t** views = scratch ? &rt->_scratchLevelViews : &rt->_levelViews;
    if (!*views) {
        *views = (uint32_t*)calloc(6 * TRI_MAX_TARGET_MIPS, sizeof(uint32_t));
        if (!*views) abort();
    }
    int index = face * TRI_MAX_TARGET_MIPS + mip;
    if (!(*views)[index]) {
        sg_image img = { scratch ? rt->_scratchImage : rt->_colorImages[0] };
        (*views)[index] = sg_make_view(&(sg_view_desc){ .color_attachment = { .image = img, .mip_level = mip, .slice = face } }).id;
    }
    return (*views)[index];
}

static void tri__ensure_render_target(TriRendererInternal* in, TriRenderTarget* rt) {
    (void)in;
    if (rt->_gpuWidth == rt->width && rt->_gpuHeight == rt->height && (rt->_colorImages[0] || rt->_depthImage)) return;
    tri__release_target_gpu(rt);
    bool colorless = rt->options.format == TRI_DEPTH_FORMAT;
    if (!colorless) {
        sg_pixel_format fmt = tri__target_color_format(rt);
        int mips = rt->mipmapCount < 1 ? 1 : (rt->mipmapCount > TRI_MAX_TARGET_MIPS ? TRI_MAX_TARGET_MIPS : rt->mipmapCount);
        for (int i = 0; i < rt->options.count; i++) {
            sg_image img = sg_make_image(&(sg_image_desc){ .usage.color_attachment = true,
                                                           .type = rt->isCube ? SG_IMAGETYPE_CUBE : SG_IMAGETYPE_2D,
                                                           .width = rt->width, .height = rt->height, .num_mipmaps = mips,
                                                           .pixel_format = fmt, .sample_count = 1, .label = "trident-rt-color" });
            rt->_colorImages[i] = img.id;
            rt->_colorViews[i] = sg_make_view(&(sg_view_desc){ .color_attachment = { .image = img } }).id;
            rt->textures[i]->_gpuImage = img.id;
            rt->textures[i]->_gpuView = tri__make_texture_view(img).id;
        }
    }
    if (rt->options.depthBuffer || rt->depthTexture) {
        sg_image img = sg_make_image(&(sg_image_desc){ .usage.depth_stencil_attachment = true, .width = rt->width, .height = rt->height,
                                                       .pixel_format = SG_PIXELFORMAT_DEPTH, .sample_count = 1, .label = "trident-rt-depth" });
        rt->_depthImage = img.id;
        rt->_depthView = sg_make_view(&(sg_view_desc){ .depth_stencil_attachment.image = img }).id;
        if (rt->depthTexture) {
            rt->depthTexture->_gpuImage = img.id;
            rt->depthTexture->_gpuView = tri__make_texture_view(img).id;
        }
    }
    rt->_gpuWidth = rt->width;
    rt->_gpuHeight = rt->height;
}

/* -------------------------------------------------------------------------- */
/* Passes                                                                      */
/* -------------------------------------------------------------------------- */

static void tri__end_pass(TriRendererInternal* in) {
    if (in->openPass) sg_end_pass();
    in->openPass = 0;
    in->openTarget = NULL;
}

static sg_color tri__clear_value(TriRendererInternal* in, TriColor c, float a, bool toScreen) {
    /* the canvas is sRGB-encoded, like three.js's default output; targets stay linear */
    (void)in;
    if (toScreen && tri__renderer->outputColorSpace == TRI_SRGB_COLOR_SPACE)
        return (sg_color){ tri_linear_to_srgb(c.r), tri_linear_to_srgb(c.g), tri_linear_to_srgb(c.b), a };
    return (sg_color){ c.r, c.g, c.b, a };
}

/* Opens a pass on `target` (NULL = screen). clear: clear color and depth. */
/* sokol clears only when a pass begins, so renderer.clear*() starts a new pass on the current
   target that clears the requested buffers and keeps the rest. */
static void tri__begin_pass_ex(TriRendererInternal* in, TriRenderTarget* target, bool clearColorBuf, bool clearDepthBuf,
                               TriColor clearColor, float clearAlpha) {
    tri__end_pass(in);
    sg_pass pass = { 0 };
    bool toScreen = target == NULL;
    sg_load_action loadColor = clearColorBuf ? SG_LOADACTION_CLEAR : SG_LOADACTION_LOAD;
    sg_load_action loadDepth = clearDepthBuf ? SG_LOADACTION_CLEAR : SG_LOADACTION_LOAD;
    if (toScreen && !in->screenPassDone) loadColor = loadDepth = SG_LOADACTION_CLEAR; /* the drawing buffer starts undefined */
    for (int i = 0; i < SG_MAX_COLOR_ATTACHMENTS; i++) {
        pass.action.colors[i].load_action = loadColor;
        pass.action.colors[i].clear_value = tri__clear_value(in, clearColor, clearAlpha, toScreen);
    }
    pass.action.depth.load_action = loadDepth;
    pass.action.depth.clear_value = 1.0f;
    pass.action.stencil.load_action = loadDepth;
    if (toScreen) {
        pass.swapchain = sglue_swapchain();
        pass.label = "trident-screen";
        in->pass.colorFormat = pass.swapchain.color_format;
        in->pass.depthFormat = pass.swapchain.depth_format;
        in->pass.sampleCount = pass.swapchain.sample_count;
        in->pass.colorCount = 1;
        in->pass.width = sapp_width();
        in->pass.height = sapp_height();
        in->pass.isScreen = true;
        in->pass.flipY = false;
        in->openPass = 1;
        in->screenPassDone = true;
    } else {
        tri__ensure_render_target(in, target);
        bool colorless = target->options.format == TRI_DEPTH_FORMAT;
        int count = colorless ? 0 : target->options.count;
        int face = target == in->currentTarget ? in->currentFace : 0;
        int mip = target == in->currentTarget ? in->currentMip : 0;
        if (!target->isCube) face = 0;
        if (mip >= target->mipmapCount) mip = target->mipmapCount - 1;
        if (mip < 0) mip = 0;
        for (int i = 0; i < count; i++) pass.attachments.colors[i] = (sg_view){ target->_colorViews[i] };
        if (count > 0 && (face > 0 || mip > 0)) {
            pass.attachments.colors[0] = (sg_view){ tri__target_level_view(target, false, face, mip) };
        }
        /* the depth buffer has one level: levels below the top render without depth */
        bool useDepth = target->_depthView && mip == 0;
        if (useDepth) pass.attachments.depth_stencil = (sg_view){ target->_depthView };
        pass.label = "trident-target";
        in->pass.colorFormat = colorless ? SG_PIXELFORMAT_NONE : tri__target_color_format(target);
        in->pass.depthFormat = useDepth ? SG_PIXELFORMAT_DEPTH : SG_PIXELFORMAT_NONE;
        in->pass.sampleCount = 1;
        in->pass.colorCount = count;
        in->pass.width = target->width >> mip > 0 ? target->width >> mip : 1;
        in->pass.height = target->height >> mip > 0 ? target->height >> mip : 1;
        in->openFace = face;
        in->openMip = mip;
        in->pass.isScreen = false;
        /* GL stores images bottom row first, D3D11 and Metal top row first. Rendering into
           targets upside down on the latter keeps every render target in the GL layout, so
           sampling them (post-processing, shadow maps, ShaderMaterial) works the same everywhere. */
        in->pass.flipY = in->topLeftOrigin;
        in->openPass = 2;
        in->openTarget = target;
    }
    sg_begin_pass(&pass);
}

static void tri__begin_pass(TriRendererInternal* in, TriRenderTarget* target, bool clear, TriColor clearColor, float clearAlpha) {
    tri__begin_pass_ex(in, target, clear, clear, clearColor, clearAlpha);
}

static void tri__apply_viewport(TriRendererInternal* in) {
    float scale = in->pass.isScreen ? sapp_dpi_scale() : 1.0f;
    /* three.js rectangles have a bottom-left origin; in a flipped target pass that is the
       top-left of the backend's own image */
    bool topLeft = in->pass.flipY;
    if (in->viewportSet) {
        sg_apply_viewportf(in->viewport[0] * scale, in->viewport[1] * scale, in->viewport[2] * scale, in->viewport[3] * scale, topLeft);
    } else if (!in->pass.isScreen && in->openTarget) {
        TriRenderTarget* t = in->openTarget;
        sg_apply_viewport(t->viewport.x, t->viewport.y, t->viewport.z, t->viewport.w, topLeft);
    }
    if (in->scissorTest && in->scissorSet) {
        sg_apply_scissor_rectf(in->scissor[0] * scale, in->scissor[1] * scale, in->scissor[2] * scale, in->scissor[3] * scale, topLeft);
    }
}

/* The projection used for drawing: flipped vertically in flipped target passes. */
static TriMatrix4 tri__pass_projection(const TriRendererInternal* in, const TriMatrix4* projection) {
    TriMatrix4 p = *projection;
    if (in->pass.flipY) {
        for (int c = 0; c < 4; c++) p.elements[c * 4 + 1] = -p.elements[c * 4 + 1];
    }
    return p;
}

void tri_renderer_clear(TriRenderer* r) {
    TriRendererInternal* in = TRI_R(r);
    if (!in->gfxReady) return;
    tri__begin_pass(in, in->currentTarget, true, in->clearColor, in->clearAlpha);
}

static sg_pipeline tri__get_pipeline(TriRendererInternal* in, const TriPipelineKey* key);
static void tri__pass_key(const TriRendererInternal* in, TriPipelineKey* key);

void tri_renderer_clear_depth(TriRenderer* r) {
    TriRendererInternal* in = TRI_R(r);
    if (!in->gfxReady) return;
    bool open = (in->openPass == 1 && !in->currentTarget) ||
                (in->openPass == 2 && in->openTarget == in->currentTarget && in->openFace == in->currentFace && in->openMip == in->currentMip);
    if (!open || in->pass.depthFormat == SG_PIXELFORMAT_NONE) {
        tri__begin_pass_ex(in, in->currentTarget, false, true, in->clearColor, in->clearAlpha);
        return;
    }
    /* Inside an open pass: draw a far-plane triangle that only writes depth. Restarting the
       pass with a depth clear would need the color contents preserved, which MSAA swapchains
       don't guarantee on every backend. */
    TriPipelineKey key;
    memset(&key, 0, sizeof(key));
    key.custom = &tri_shader_clear_depth;
    key.attrFormat[0] = SG_VERTEXFORMAT_FLOAT3;
    key.cull = SG_CULLMODE_NONE;
    key.depthCompare = SG_COMPAREFUNC_ALWAYS;
    key.depthWrite = 1;
    key.colorWrite = 0;
    key.indexType = SG_INDEXTYPE_NONE;
    tri__pass_key(in, &key);
    key.flipY = 0;
    sg_apply_pipeline(tri__get_pipeline(in, &key));
    sg_apply_viewport(0, 0, in->pass.width, in->pass.height, false);
    sg_bindings bind = { 0 };
    bind.vertex_buffers[0] = in->fullscreenBuffer;
    sg_apply_bindings(&bind);
    float block[4] = { 1, 1, 0, 0 }; /* tri_flip */
    sg_apply_uniforms(0, &SG_RANGE(block));
    sg_draw(0, 3, 1);
    tri__apply_viewport(in);
}

void tri_renderer_clear_color(TriRenderer* r) {
    TriRendererInternal* in = TRI_R(r);
    if (!in->gfxReady) return;
    tri__begin_pass_ex(in, in->currentTarget, true, false, in->clearColor, in->clearAlpha);
}

/* -------------------------------------------------------------------------- */
/* Pipelines                                                                   */
/* -------------------------------------------------------------------------- */

/* ShaderMaterial programs: sg_shader_desc from the data that tools/compile_shader_material.py
   generated. Bind slots: uniform block = stage (0 vertex, 1 fragment); views, samplers and
   pairs share one slot per texture; the backend register numbers equal the slots. */
static sg_shader tri__custom_shader(TriRendererInternal* in, const TriShaderSource* src) {
    for (int i = 0; i < in->customProgramCount; i++)
        if (in->customPrograms[i].source == src) return in->customPrograms[i].shader;
    int b;
    switch (sg_query_backend()) {
    case SG_BACKEND_GLCORE: b = 0; break;
    case SG_BACKEND_GLES3: b = 1; break;
    case SG_BACKEND_D3D11: b = 2; break;
    case SG_BACKEND_METAL_MACOS: b = 3; break;
    default: TRI_LOG_ERROR("ShaderMaterial is not supported on this backend"); return (sg_shader){ 0 };
    }
    sg_shader_desc d = { 0 };
    d.vertex_func.source = src->vertex[b];
    d.fragment_func.source = src->fragment[b];
    if (b == 2) { d.vertex_func.d3d11_target = "vs_5_0"; d.fragment_func.d3d11_target = "ps_5_0"; }
    if (b == 3) { d.vertex_func.entry = "main0"; d.fragment_func.entry = "main0"; }
    for (int i = 0; i < src->attributeCount && i < SG_MAX_VERTEX_ATTRIBUTES; i++) {
        if (!src->attributes[i].live) continue;
        d.attrs[i].base_type = SG_SHADERATTRBASETYPE_FLOAT;
        d.attrs[i].glsl_name = src->attributes[i].name;
        d.attrs[i].hlsl_sem_name = "TEXCOORD";
        d.attrs[i].hlsl_sem_index = (uint8_t)i;
    }
    for (int s = 0; s < 2; s++) {
        if (!src->blockSize[s]) continue;
        sg_shader_uniform_block* ub = &d.uniform_blocks[s];
        ub->stage = s == 0 ? SG_SHADERSTAGE_VERTEX : SG_SHADERSTAGE_FRAGMENT;
        ub->size = src->blockSize[s];
        ub->layout = SG_UNIFORMLAYOUT_STD140;
        ub->hlsl_register_b_n = (uint8_t)s;
        ub->msl_buffer_n = (uint8_t)s;
        ub->glsl_uniforms[0].type = SG_UNIFORMTYPE_FLOAT4;
        ub->glsl_uniforms[0].array_count = (uint16_t)(src->blockSize[s] / 16);
        ub->glsl_uniforms[0].glsl_name = src->blockGlslName[s];
    }
    for (int i = 0; i < src->textureCount; i++) {
        const TriShaderTextureInfo* t = &src->textures[i];
        if (!t->live) continue;
        sg_shader_stage stage = t->stage == 0 ? SG_SHADERSTAGE_VERTEX : SG_SHADERSTAGE_FRAGMENT;
        d.views[t->slot].texture = (sg_shader_texture_view){
            .stage = stage, .image_type = t->cube ? SG_IMAGETYPE_CUBE : SG_IMAGETYPE_2D,
            .sample_type = SG_IMAGESAMPLETYPE_FLOAT, .hlsl_register_t_n = t->slot, .msl_texture_n = t->slot };
        d.samplers[t->slot] = (sg_shader_sampler){
            .stage = stage, .sampler_type = SG_SAMPLERTYPE_FILTERING, .hlsl_register_s_n = t->slot, .msl_sampler_n = t->slot };
        d.texture_sampler_pairs[t->slot] = (sg_shader_texture_sampler_pair){
            .stage = stage, .view_slot = t->slot, .sampler_slot = t->slot, .glsl_name = t->glslName };
    }
    d.label = src->name;
    sg_shader shd = sg_make_shader(&d);
    if (in->customProgramCount < TRI_MAX_CUSTOM_PROGRAMS) {
        in->customPrograms[in->customProgramCount].source = src;
        in->customPrograms[in->customProgramCount].shader = shd;
        in->customProgramCount++;
    } else {
        TRI_LOG_ERROR("too many ShaderMaterial programs (max %d)", TRI_MAX_CUSTOM_PROGRAMS);
    }
    return shd;
}

static sg_pipeline tri__get_pipeline(TriRendererInternal* in, const TriPipelineKey* key) {
    for (int i = 0; i < in->pipelineCount; i++)
        if (memcmp(&in->pipelines[i].key, key, sizeof(*key)) == 0) return in->pipelines[i].pipeline;

    sg_pipeline_desc desc = { 0 };
    if (key->custom) {
        desc.shader = tri__custom_shader(in, key->custom);
        for (int i = 0; i < 8; i++) {
            if (!key->attrFormat[i]) continue;
            desc.layout.attrs[i] = (sg_vertex_attr_state){ .buffer_index = i, .format = (sg_vertex_format)key->attrFormat[i] };
            if (key->instanceMask & (1u << i)) desc.layout.buffers[i].step_func = SG_VERTEXSTEP_PER_INSTANCE;
        }
    } else if (key->program == TRI_PROGRAM_BACKGROUND) {
        desc.shader = tri__program(in, key->program)->shader;
        desc.layout.attrs[ATTR_background_position] = (sg_vertex_attr_state){ .buffer_index = 0, .format = SG_VERTEXFORMAT_FLOAT3 };
    } else {
        desc.shader = tri__program(in, key->program)->shader;
        int variant = key->program % TRI_VARIANT_COUNT;
        desc.layout.attrs[0] = (sg_vertex_attr_state){ .buffer_index = 0, .format = SG_VERTEXFORMAT_FLOAT3 };
        /* typed attributes (normals as BYTE4N etc.) set attrFormat; missing ones read the float zero buffer */
#define TRI__FMT(slot, def) (key->attrFormat[slot] ? (sg_vertex_format)key->attrFormat[slot] : (def))
        desc.layout.attrs[1] = (sg_vertex_attr_state){ .buffer_index = 1, .format = TRI__FMT(1, SG_VERTEXFORMAT_FLOAT3) };
        desc.layout.attrs[2] = (sg_vertex_attr_state){ .buffer_index = 2, .format = TRI__FMT(2, SG_VERTEXFORMAT_FLOAT2) };
        desc.layout.attrs[3] = (sg_vertex_attr_state){ .buffer_index = 3, .format = TRI__FMT(3, key->colorItemSize == 3 ? SG_VERTEXFORMAT_FLOAT3 : SG_VERTEXFORMAT_FLOAT4) };
        if (variant == TRI_VARIANT_INST) {
            desc.layout.buffers[4].step_func = SG_VERTEXSTEP_PER_INSTANCE;
            desc.layout.buffers[4].stride = 64;
            for (int c = 0; c < 4; c++)
                desc.layout.attrs[4 + c] = (sg_vertex_attr_state){ .buffer_index = 4, .offset = c * 16, .format = SG_VERTEXFORMAT_FLOAT4 };
            desc.layout.buffers[5].step_func = SG_VERTEXSTEP_PER_INSTANCE;
            desc.layout.buffers[5].stride = 12;
            desc.layout.attrs[8] = (sg_vertex_attr_state){ .buffer_index = 5, .format = SG_VERTEXFORMAT_FLOAT3 };
        } else if (variant == TRI_VARIANT_SKIN) {
            desc.layout.attrs[4] = (sg_vertex_attr_state){ .buffer_index = 4, .format = SG_VERTEXFORMAT_FLOAT4 };
            desc.layout.attrs[5] = (sg_vertex_attr_state){ .buffer_index = 5, .format = SG_VERTEXFORMAT_FLOAT4 };
        }
        /* uv1 follows each variant's attributes (see vs_main) */
        int uv1Loc = variant == TRI_VARIANT_INST ? 9 : (variant == TRI_VARIANT_SKIN ? 6 : 4);
        desc.layout.attrs[uv1Loc] = (sg_vertex_attr_state){ .buffer_index = 6, .format = TRI__FMT(6, SG_VERTEXFORMAT_FLOAT2) };
        desc.layout.attrs[uv1Loc + 1] = (sg_vertex_attr_state){ .buffer_index = 7, .format = TRI__FMT(7, SG_VERTEXFORMAT_FLOAT3) };
#undef TRI__FMT
    }
    desc.index_type = (sg_index_type)key->indexType;
    desc.primitive_type = key->primitive ? (sg_primitive_type)key->primitive : SG_PRIMITIVETYPE_TRIANGLES;
    /* three.js convention is CCW; a flipped pass mirrors the image, which mirrors the winding */
    desc.face_winding = key->flipY ? SG_FACEWINDING_CW : SG_FACEWINDING_CCW;
    desc.cull_mode = (sg_cull_mode)key->cull;
    desc.depth.compare = (sg_compare_func)key->depthCompare;
    desc.depth.write_enabled = key->depthWrite != 0;
    desc.depth.pixel_format = (sg_pixel_format)key->depthFormat;
    if (desc.depth.pixel_format == SG_PIXELFORMAT_NONE) {
        /* a target without a depth buffer (three.js: depthBuffer false) */
        desc.depth.compare = SG_COMPAREFUNC_ALWAYS;
        desc.depth.write_enabled = false;
    }
    desc.sample_count = key->sampleCount;
    desc.color_count = key->colorCount;
    for (int i = 0; i < key->colorCount; i++) {
        desc.colors[i].pixel_format = (sg_pixel_format)key->colorFormat;
        desc.colors[i].write_mask = key->colorWrite ? SG_COLORMASK_RGBA : SG_COLORMASK_NONE;
        if (key->blending == 1) {
            /* NormalBlending, non-premultiplied */
            desc.colors[i].blend = (sg_blend_state){
                .enabled = true,
                .src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA, .dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .src_factor_alpha = SG_BLENDFACTOR_ONE, .dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            };
        } else if (key->blending == 3) {
            /* AdditiveBlending, premultipliedAlpha */
            desc.colors[i].blend = (sg_blend_state){
                .enabled = true,
                .src_factor_rgb = SG_BLENDFACTOR_ONE, .dst_factor_rgb = SG_BLENDFACTOR_ONE,
                .src_factor_alpha = SG_BLENDFACTOR_ONE, .dst_factor_alpha = SG_BLENDFACTOR_ONE,
            };
        } else if (key->blending == 4) {
            /* NormalBlending, premultipliedAlpha */
            desc.colors[i].blend = (sg_blend_state){
                .enabled = true,
                .src_factor_rgb = SG_BLENDFACTOR_ONE, .dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .src_factor_alpha = SG_BLENDFACTOR_ONE, .dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            };
        } else if (key->blending == 2) {
            /* AdditiveBlending, non-premultiplied */
            desc.colors[i].blend = (sg_blend_state){
                .enabled = true,
                .src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA, .dst_factor_rgb = SG_BLENDFACTOR_ONE,
                .src_factor_alpha = SG_BLENDFACTOR_SRC_ALPHA, .dst_factor_alpha = SG_BLENDFACTOR_ONE,
            };
        }
    }
    desc.label = "trident-pipeline";
    sg_pipeline pip = sg_make_pipeline(&desc);
    if (in->pipelineCount < TRI_MAX_PIPELINES) {
        in->pipelines[in->pipelineCount].key = *key;
        in->pipelines[in->pipelineCount].pipeline = pip;
        in->pipelineCount++;
    } else {
        TRI_LOG_ERROR("pipeline cache is full");
    }
    return pip;
}

static void tri__pass_key(const TriRendererInternal* in, TriPipelineKey* key) {
    key->flipY = in->pass.flipY ? 1 : 0;
    key->colorFormat = (uint8_t)in->pass.colorFormat;
    key->depthFormat = (uint8_t)in->pass.depthFormat;
    key->sampleCount = (uint8_t)in->pass.sampleCount;
    key->colorCount = (uint8_t)in->pass.colorCount;
}

/* -------------------------------------------------------------------------- */
/* Scene traversal                                                             */
/* -------------------------------------------------------------------------- */

static int tri__kind_for(const TriMaterial* m) {
    switch (m->materialType) {
    case TRI_MESH_LAMBERT_MATERIAL: return TRI_KIND_LAMBERT;
    case TRI_MESH_PHONG_MATERIAL: return TRI_KIND_PHONG;
    case TRI_MESH_STANDARD_MATERIAL: return TRI_KIND_STANDARD;
    case TRI_MESH_NORMAL_MATERIAL: return TRI_KIND_NORMAL;
    case TRI_LINE_BASIC_MATERIAL:
    case TRI_MESH_BASIC_MATERIAL:
    default: return TRI_KIND_BASIC;
    }
}

static int tri__variant_for(const TriObject3D* o) {
    if (o->objectType == TRI_INSTANCED_MESH) return TRI_VARIANT_INST;
    if (o->objectType == TRI_SKINNED_MESH) {
        const TriSkinnedMesh* sm = (const TriSkinnedMesh*)o;
        TriBufferAttribute* si = sm->geometry ? tri_buffer_geometry_get_attribute(sm->geometry, "skinIndex") : NULL;
        TriBufferAttribute* sw = sm->geometry ? tri_buffer_geometry_get_attribute(sm->geometry, "skinWeight") : NULL;
        if (sm->skeleton && si && sw && si->arrayType == TRI_FLOAT32 && sw->arrayType == TRI_FLOAT32 &&
            si->itemSize == 4 && sw->itemSize == 4)
            return TRI_VARIANT_SKIN;
    }
    return TRI_VARIANT_STD;
}

static void tri__push_item(TriRenderItem** arr, int* count, int* cap, TriRenderItem item) {
    if (*count == *cap) {
        *cap = *cap ? *cap * 2 : 64;
        *arr = (TriRenderItem*)realloc(*arr, sizeof(TriRenderItem) * (size_t)*cap);
        if (!*arr) abort();
    }
    (*arr)[(*count)++] = item;
}

static void tri__set4(float* dst, float x, float y, float z, float w) { dst[0] = x; dst[1] = y; dst[2] = z; dst[3] = w; }

static TriVector3 tri__target_position(TriObject3D* target) {
    if (!target) return tri_vec3(0, 0, 0);
    if (!target->parent) tri_object3d_update_matrix_world(target, false);
    return tri_vec3_set_from_matrix_position(&target->matrixWorld);
}

static void tri__project_object(TriRenderer* r, TriObject3D* o, const TriCamera* camera, const TriMatrix4* viewProj) {
    TriRendererInternal* in = TRI_R(r);
    if (!o->visible) return;
    fs_lights_t* L = &in->lights;
    const TriMatrix4* view = &camera->matrixWorldInverse;
    if (tri__is_mesh(o)) {
        TriMesh* mesh = (TriMesh*)o;
        if (o->objectType == TRI_SKINNED_MESH) {
            TriSkeleton* sk = ((TriSkinnedMesh*)o)->skeleton;
            if (sk && sk->_frame != in->renderCount) {
                tri_skeleton_update(sk);
                sk->_frame = in->renderCount;
            }
        }
        if (mesh->geometry && mesh->material && mesh->material->visible) {
            TriVector3 p = tri_vec3_set_from_matrix_position(&o->matrixWorld);
            p = tri_vec3_apply_matrix4(p, viewProj);
            TriRenderItem item = { mesh, mesh->material, tri__kind_for(mesh->material), p.z, o->renderOrder, in->itemOrder++ };
            if (mesh->material->transparent) tri__push_item(&in->transparent, &in->transparentCount, &in->transparentCap, item);
            else tri__push_item(&in->opaque, &in->opaqueCount, &in->opaqueCap, item);
        }
    } else {
        switch (o->objectType) {
        case TRI_AMBIENT_LIGHT: {
            TriLight* l = (TriLight*)o;
            L->ambientLightColor[0] += l->color.r * l->intensity;
            L->ambientLightColor[1] += l->color.g * l->intensity;
            L->ambientLightColor[2] += l->color.b * l->intensity;
            break;
        }
        case TRI_LIGHT_PROBE_GRID: {
            /* one grid per render: the highest priority, the latest on ties */
            TriLightProbeGrid* g = (TriLightProbeGrid*)o;
            if (g->texture && (!in->probeGrid || g->priority >= in->probeGrid->priority)) {
                in->probeGrid = g;
                tri__set4(L->probesMin, g->boundingBox.min.x, g->boundingBox.min.y, g->boundingBox.min.z, 1);
                tri__set4(L->probesMax, g->boundingBox.max.x, g->boundingBox.max.y, g->boundingBox.max.z, 0);
                tri__set4(L->probesResolution, g->resolution.x, g->resolution.y, g->resolution.z, 0);
            }
            break;
        }
        case TRI_HEMISPHERE_LIGHT: {
            TriHemisphereLight* l = (TriHemisphereLight*)o;
            TriVector3 d = tri_vec3_transform_direction(tri_vec3_set_from_matrix_position(&o->matrixWorld), view);
            tri__set4(L->hemiSkyColor, l->color.r * l->intensity, l->color.g * l->intensity, l->color.b * l->intensity, 1);
            tri__set4(L->hemiGroundColor, l->groundColor.r * l->intensity, l->groundColor.g * l->intensity, l->groundColor.b * l->intensity, 0);
            tri__set4(L->hemiDirection, d.x, d.y, d.z, 0);
            break;
        }
        case TRI_DIRECTIONAL_LIGHT: {
            TriDirectionalLight* l = (TriDirectionalLight*)o;
            if (in->dirCount >= TRI_MAX_DIR_LIGHTS) { TRI_LOG_WARN("too many directional lights (max %d)", TRI_MAX_DIR_LIGHTS); break; }
            TriVector3 from = tri_vec3_set_from_matrix_position(&o->matrixWorld);
            TriVector3 dir = tri_vec3_transform_direction(tri_vec3_sub(from, tri__target_position(l->target)), view);
            int i = in->dirCount++;
            float shadowIndex = -1;
            if (r->shadowMap.enabled && o->castShadow && l->shadow && in->shadowCount < TRI_MAX_SHADOWS) {
                shadowIndex = (float)in->shadowCount;
                in->shadowLights[in->shadowCount++] = (TriShadowLight){ (TriLight*)l, l->shadow };
            }
            tri__set4(L->dirDirection[i], dir.x, dir.y, dir.z, 0);
            tri__set4(L->dirColor[i], l->color.r * l->intensity, l->color.g * l->intensity, l->color.b * l->intensity, shadowIndex);
            break;
        }
        case TRI_POINT_LIGHT: {
            TriPointLight* l = (TriPointLight*)o;
            if (in->pointCount >= TRI_MAX_POINT_LIGHTS) { TRI_LOG_WARN("too many point lights (max %d)", TRI_MAX_POINT_LIGHTS); break; }
            TriVector3 p = tri_vec3_apply_matrix4(tri_vec3_set_from_matrix_position(&o->matrixWorld), view);
            int i = in->pointCount++;
            tri__set4(L->pointPosition[i], p.x, p.y, p.z, 0);
            tri__set4(L->pointColor[i], l->color.r * l->intensity, l->color.g * l->intensity, l->color.b * l->intensity, 0);
            tri__set4(L->pointParams[i], l->distance, l->decay, 0, 0);
            break;
        }
        case TRI_SPOT_LIGHT: {
            TriSpotLight* l = (TriSpotLight*)o;
            if (in->spotCount >= TRI_MAX_SPOT_LIGHTS) { TRI_LOG_WARN("too many spot lights (max %d)", TRI_MAX_SPOT_LIGHTS); break; }
            TriVector3 from = tri_vec3_set_from_matrix_position(&o->matrixWorld);
            TriVector3 p = tri_vec3_apply_matrix4(from, view);
            TriVector3 dir = tri_vec3_transform_direction(tri_vec3_sub(from, tri__target_position(l->target)), view);
            int i = in->spotCount++;
            float shadowIndex = -1;
            if (r->shadowMap.enabled && o->castShadow && l->shadow && in->shadowCount < TRI_MAX_SHADOWS) {
                shadowIndex = (float)in->shadowCount;
                in->shadowLights[in->shadowCount++] = (TriShadowLight){ (TriLight*)l, l->shadow };
            }
            tri__set4(L->spotPosition[i], p.x, p.y, p.z, 0);
            tri__set4(L->spotDirection[i], dir.x, dir.y, dir.z, 0);
            tri__set4(L->spotColor[i], l->color.r * l->intensity, l->color.g * l->intensity, l->color.b * l->intensity, shadowIndex);
            tri__set4(L->spotParams[i], l->distance, l->decay, cosf(l->angle), cosf(l->angle * (1 - l->penumbra)));
            break;
        }
        default: break;
        }
    }
    for (int i = 0; i < o->childrenCount; i++) tri__project_object(r, o->children[i], camera, viewProj);
}

/* three.js painterSortStable / reversePainterSortStable */
static int tri__cmp_opaque(const void* pa, const void* pb) {
    const TriRenderItem* a = (const TriRenderItem*)pa;
    const TriRenderItem* b = (const TriRenderItem*)pb;
    if (a->renderOrder != b->renderOrder) return a->renderOrder - b->renderOrder;
    if (a->kind != b->kind) return a->kind - b->kind;
    if (a->z != b->z) return a->z < b->z ? -1 : 1;
    return a->order - b->order;
}

static int tri__cmp_transparent(const void* pa, const void* pb) {
    const TriRenderItem* a = (const TriRenderItem*)pa;
    const TriRenderItem* b = (const TriRenderItem*)pb;
    if (a->renderOrder != b->renderOrder) return a->renderOrder - b->renderOrder;
    if (a->z != b->z) return a->z > b->z ? -1 : 1;
    return a->order - b->order;
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                     */
/* -------------------------------------------------------------------------- */

static void tri__copy_mat4(float* dst, const TriMatrix4* m) { memcpy(dst, m->elements, sizeof(float) * 16); }

typedef struct TriDrawContext {
    const TriCamera* camera;
    TriScene*        scene;       /* NULL if the root isn't a Scene */
    bool             depthOnly;   /* shadow pass */
    bool             toScreen;
} TriDrawContext;

static TriColor tri__color_or(const TriColor* c) { return c ? *c : tri_color_rgb(1, 1, 1); }

/* Material-specific fields, read through the shared struct layout. */
typedef struct TriMaterialView {
    TriColor color, emissive, specular;
    float shininess, roughness, metalness, aoMapIntensity, emissiveIntensity, envMapIntensity, lightMapIntensity;
    TriVector2 normalScale;
    TriTexture *map, *normalMap, *roughnessMap, *metalnessMap, *aoMap, *emissiveMap, *envMap, *lightMap;
} TriMaterialView;

static TriMaterialView tri__material_view(TriMaterial* m) {
    TriMaterialView v;
    memset(&v, 0, sizeof(v));
    v.color = tri_color_rgb(1, 1, 1);
    v.aoMapIntensity = 1;
    v.emissiveIntensity = 1;
    v.envMapIntensity = 1;
    v.normalScale = tri_vec2(1, 1);
    switch (m->materialType) {
    case TRI_MESH_BASIC_MATERIAL: {
        TriMeshBasicMaterial* b = (TriMeshBasicMaterial*)m;
        v.color = b->color; v.map = b->map; v.aoMap = b->aoMap; v.aoMapIntensity = b->aoMapIntensity;
        v.lightMap = b->lightMap; v.lightMapIntensity = b->lightMapIntensity;
        break;
    }
    case TRI_MESH_LAMBERT_MATERIAL: {
        TriMeshLambertMaterial* l = (TriMeshLambertMaterial*)m;
        v.color = l->color; v.emissive = l->emissive; v.emissiveIntensity = l->emissiveIntensity;
        v.map = l->map; v.emissiveMap = l->emissiveMap; v.normalMap = l->normalMap; v.normalScale = l->normalScale;
        v.aoMap = l->aoMap; v.aoMapIntensity = l->aoMapIntensity;
        v.lightMap = l->lightMap; v.lightMapIntensity = l->lightMapIntensity;
        break;
    }
    case TRI_MESH_PHONG_MATERIAL: {
        TriMeshPhongMaterial* p = (TriMeshPhongMaterial*)m;
        v.color = p->color; v.emissive = p->emissive; v.emissiveIntensity = p->emissiveIntensity;
        v.specular = p->specular; v.shininess = p->shininess;
        v.map = p->map; v.emissiveMap = p->emissiveMap; v.normalMap = p->normalMap; v.normalScale = p->normalScale;
        v.aoMap = p->aoMap; v.aoMapIntensity = p->aoMapIntensity;
        v.lightMap = p->lightMap; v.lightMapIntensity = p->lightMapIntensity;
        break;
    }
    case TRI_MESH_STANDARD_MATERIAL: {
        TriMeshStandardMaterial* s = (TriMeshStandardMaterial*)m;
        v.color = s->color; v.roughness = s->roughness; v.metalness = s->metalness;
        v.map = s->map; v.roughnessMap = s->roughnessMap; v.metalnessMap = s->metalnessMap;
        v.normalMap = s->normalMap; v.normalScale = s->normalScale;
        v.aoMap = s->aoMap; v.aoMapIntensity = s->aoMapIntensity;
        v.lightMap = s->lightMap; v.lightMapIntensity = s->lightMapIntensity;
        v.emissive = s->emissive; v.emissiveIntensity = s->emissiveIntensity; v.emissiveMap = s->emissiveMap;
        v.envMap = s->envMap; v.envMapIntensity = s->envMapIntensity;
        break;
    }
    case TRI_MESH_NORMAL_MATERIAL: {
        TriMeshNormalMaterial* n = (TriMeshNormalMaterial*)m;
        v.normalMap = n->normalMap; v.normalScale = n->normalScale;
        break;
    }
    case TRI_LINE_BASIC_MATERIAL: v.color = ((TriLineBasicMaterial*)m)->color; break;
    default: break;
    }
    (void)tri__color_or;
    return v;
}

/* three.js constants -> shader tone mapping ids (see toneMap() in the shader) */
float tri__tone_mapping_id(TriToneMapping t) {
    switch (t) {
    case TRI_LINEAR_TONE_MAPPING: return 1;
    case TRI_REINHARD_TONE_MAPPING: return 2;
    case TRI_CINEON_TONE_MAPPING: return 3;
    case TRI_ACES_FILMIC_TONE_MAPPING: return 4;
    case TRI_AGX_TONE_MAPPING: return 5;
    case TRI_NEUTRAL_TONE_MAPPING: return 6;
    default: return 0;
    }
}

static void tri__write_builtin(uint8_t* block, const TriShaderUniformInfo* u, const float* v, int floats) {
    memcpy(block + u->offset, v, sizeof(float) * (size_t)floats);
}

static void tri__draw_shader_item(TriRenderer* r, const TriRenderItem* item, const TriDrawContext* ctx);

/* three.js: the output color space is renderer.outputColorSpace on screen, and the target
   texture's color space in a render target. */
static bool tri__srgb_output(TriRenderer* r, bool toScreen) {
    TriRendererInternal* in = TRI_R(r);
    if (toScreen) return r->outputColorSpace == TRI_SRGB_COLOR_SPACE;
    return in->currentTarget && in->currentTarget->texture && in->currentTarget->texture->colorSpace == TRI_SRGB_COLOR_SPACE;
}

static void tri__draw_item(TriRenderer* r, const TriRenderItem* item, const TriDrawContext* ctx) {
    if (!ctx->depthOnly && item->material->materialType == TRI_SHADER_MATERIAL) {
        tri__draw_shader_item(r, item, ctx);
        return;
    }
    TriRendererInternal* in = TRI_R(r);
    TriMesh* mesh = item->mesh;
    TriBufferGeometry* g = mesh->geometry;
    TriMaterial* m = item->material;
    const TriCamera* camera = ctx->camera;
    int variant = tri__variant_for((TriObject3D*)mesh);
    int kind = ctx->depthOnly ? TRI_KIND_DEPTH : item->kind;

    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(g, "position");
    if (!pos || pos->arrayType != TRI_FLOAT32 || pos->itemSize != 3) {
        TRI_LOG_WARN("mesh %u: geometry needs a 3-component float 'position' attribute", mesh->id);
        return;
    }
    TriBufferAttribute* nrm = tri_buffer_geometry_get_attribute(g, "normal");
    TriBufferAttribute* uv = tri_buffer_geometry_get_attribute(g, "uv");
    TriBufferAttribute* uv1 = tri_buffer_geometry_get_attribute(g, "uv1");
    TriBufferAttribute* col = m->vertexColors ? tri_buffer_geometry_get_attribute(g, "color") : NULL;
    TriBufferAttribute* irr = tri_buffer_geometry_get_attribute(g, "irradiance");
    if (nrm && (!tri__vertex_format(nrm) || nrm->itemSize < 3 || nrm->count < pos->count)) nrm = NULL;
    if (uv && (!tri__vertex_format(uv) || uv->itemSize < 2 || uv->count < pos->count)) uv = NULL;
    if (uv1 && (!tri__vertex_format(uv1) || uv1->itemSize < 2 || uv1->count < pos->count)) uv1 = NULL;
    if (col && (!tri__vertex_format(col) || col->itemSize < 3 || col->count < pos->count)) col = NULL;
    if (irr && (!tri__vertex_format(irr) || irr->itemSize < 3 || irr->count < pos->count)) irr = NULL;

    int instances = 1;
    TriInstancedMesh* im = variant == TRI_VARIANT_INST ? (TriInstancedMesh*)mesh : NULL;
    if (im) {
        instances = im->count < im->instanceMatrix->count ? im->count : im->instanceMatrix->count;
        if (instances <= 0) return;
    }
    /* one zero buffer, big enough for every missing attribute of this draw
       (fetching it again with a bigger size would replace the buffer) */
    size_t zeroBytes = (size_t)pos->count * 16;
    if (im && (size_t)instances * 12 > zeroBytes) zeroBytes = (size_t)instances * 12;
    sg_buffer zero = tri__zero_buffer(in, zeroBytes);
    sg_bindings bind = { 0 };
    bind.vertex_buffers[0] = tri__upload_attribute(pos, false);
    bind.vertex_buffers[1] = nrm ? tri__upload_attribute(nrm, false) : zero;
    bind.vertex_buffers[2] = uv ? tri__upload_attribute(uv, false) : zero;
    bind.vertex_buffers[3] = col ? tri__upload_attribute(col, false) : zero;
    bind.vertex_buffers[6] = uv1 ? tri__upload_attribute(uv1, false) : zero;
    bind.vertex_buffers[7] = irr ? tri__upload_attribute(irr, false) : zero;
    bool instanceColors = false;
    if (im) {
        bind.vertex_buffers[4] = tri__upload_attribute(im->instanceMatrix, false);
        if (im->instanceColor) {
            bind.vertex_buffers[5] = tri__upload_attribute(im->instanceColor, false);
            instanceColors = true;
        } else {
            bind.vertex_buffers[5] = zero;
        }
    }
    TriSkinnedMesh* skinned = variant == TRI_VARIANT_SKIN ? (TriSkinnedMesh*)mesh : NULL;
    if (skinned) {
        bind.vertex_buffers[4] = tri__upload_attribute(tri_buffer_geometry_get_attribute(g, "skinIndex"), false);
        bind.vertex_buffers[5] = tri__upload_attribute(tri_buffer_geometry_get_attribute(g, "skinWeight"), false);
    }

    TriPipelineKey key;
    memset(&key, 0, sizeof(key));
    key.program = (uint8_t)(kind * TRI_VARIANT_COUNT + variant);
    TriSide side = m->side;
    /* shadow pass: PCF renders the opposite side (three.js shadowSide), VSM the material's side */
    if (ctx->depthOnly && r->shadowMap.type != TRI_VSM_SHADOW_MAP) side = m->side == TRI_FRONT_SIDE ? TRI_BACK_SIDE : (m->side == TRI_BACK_SIDE ? TRI_FRONT_SIDE : TRI_DOUBLE_SIDE);
    key.cull = (uint8_t)(side == TRI_FRONT_SIDE ? SG_CULLMODE_BACK : (side == TRI_BACK_SIDE ? SG_CULLMODE_FRONT : SG_CULLMODE_NONE));
    if (!ctx->depthOnly) {
        if (m->blending == TRI_ADDITIVE_BLENDING) key.blending = m->premultipliedAlpha ? 3 : 2;
        else if (m->blending == TRI_NORMAL_BLENDING && m->transparent) key.blending = m->premultipliedAlpha ? 4 : 1;
    }
    key.depthCompare = (uint8_t)(m->depthTest ? SG_COMPAREFUNC_LESS_EQUAL : SG_COMPAREFUNC_ALWAYS);
    key.depthWrite = m->depthWrite ? 1 : 0;
    key.colorWrite = m->colorWrite ? 1 : 0;
    key.colorItemSize = (uint8_t)(col ? col->itemSize : 4);
    if (nrm) key.attrFormat[1] = tri__vertex_format(nrm);
    if (uv) key.attrFormat[2] = tri__vertex_format(uv);
    if (col) key.attrFormat[3] = tri__vertex_format(col);
    if (uv1) key.attrFormat[6] = tri__vertex_format(uv1);
    if (irr) key.attrFormat[7] = tri__vertex_format(irr);
    TriObjectType otype = mesh->objectType;
    bool isLine = otype == TRI_LINE_SEGMENTS || otype == TRI_LINE || otype == TRI_CAMERA_HELPER || otype == TRI_SKELETON_HELPER;
    key.primitive = (uint8_t)(otype == TRI_LINE ? SG_PRIMITIVETYPE_LINE_STRIP : (isLine ? SG_PRIMITIVETYPE_LINES : SG_PRIMITIVETYPE_TRIANGLES));
    if (isLine) key.cull = SG_CULLMODE_NONE;

    int count = pos->count;
    if (g->index) {
        bind.index_buffer = tri__upload_attribute(g->index, true);
        key.indexType = (uint8_t)(g->index->arrayType == TRI_UINT16 ? SG_INDEXTYPE_UINT16 : SG_INDEXTYPE_UINT32);
        count = g->index->count;
    } else {
        key.indexType = SG_INDEXTYPE_NONE;
    }
    int start = g->drawRange.start;
    if (g->drawRange.count >= 0 && start + g->drawRange.count < count) count = start + g->drawRange.count;
    count -= start;
    if (count <= 0) return;
    tri__pass_key(in, &key);

    /* textures */
    TriMaterialView mv = tri__material_view(m);
    sg_view views[7];
    sg_sampler samplers[7];
    TriTexture* maps[7] = { mv.map, mv.normalMap, mv.roughnessMap, mv.metalnessMap, mv.aoMap, mv.emissiveMap, NULL };
    bool has[7] = { false };
    for (int i = 0; i < 6; i++) {
        has[i] = tri__texture_binding(in, maps[i], &views[i], &samplers[i]);
        if (!has[i]) { views[i] = in->whiteView; samplers[i] = in->linearSampler; }
    }
    sg_view lightMapView = in->whiteView;
    sg_sampler lightMapSampler = in->linearSampler;
    bool hasLightMap = !ctx->depthOnly && tri__texture_binding(in, mv.lightMap, &lightMapView, &lightMapSampler);
    if (!hasLightMap) { lightMapView = in->whiteView; lightMapSampler = in->linearSampler; }
    views[6] = in->cubeView;
    samplers[6] = in->linearSampler;
    /* environment: material.envMap || scene.environment, prefiltered (PMREM); prepared at the
       start of render() so no passes are interrupted here */
    float envMaxLod = 0, envIntensity = mv.envMapIntensity;
    bool hasEnv = false;
    if (!ctx->depthOnly && kind == TRI_KIND_STANDARD) {
        TriTexture* envTex = mv.envMap;
        if (!envTex && ctx->scene && ctx->scene->environment) {
            envTex = ctx->scene->environment;
            envIntensity = ctx->scene->environmentIntensity;
        }
        TriRenderTarget* pmrem = envTex ? tri__environment_pmrem(r, envTex) : NULL;
        if (pmrem && tri__texture_binding(in, pmrem->texture, &views[6], &samplers[6])) {
            hasEnv = true;
            envMaxLod = (float)(pmrem->mipmapCount - 1);
        }
    }

    TriProgram* prog = tri__program(in, key.program);
    sg_apply_pipeline(tri__get_pipeline(in, &key));
    for (int i = 0; i < 7; i++) {
        bind.views[i] = views[i];
        bind.samplers[i] = samplers[i];
    }
    bind.views[VIEW_lightMap] = lightMapView;
    bind.samplers[SMP_lightMapSampler] = lightMapSampler;
    bind.views[VIEW_probesSH] = in->probeView;
    if (in->probeGrid && !ctx->depthOnly) {
        sg_view pv;
        sg_sampler ps;
        if (tri__texture_binding(in, in->probeGrid->texture, &pv, &ps)) bind.views[VIEW_probesSH] = pv;
    }
    bind.samplers[SMP_probesSampler] = in->linearSampler;
    bind.views[VIEW_dfgLUT] = in->dfgView;
    bind.samplers[SMP_dfgSampler] = in->linearSampler;
    bind.views[VIEW_shadowMap0] = in->depthView;
    bind.views[VIEW_shadowMap1] = in->depthView;
    for (int s = 0; s < in->shadowCount && !ctx->depthOnly; s++) {
        TriRenderTarget* map = in->shadowLights[s].shadow->map;
        if (map && map->_depthImage && map->depthTexture && map->depthTexture->_gpuView)
            bind.views[VIEW_shadowMap0 + s] = (sg_view){ map->depthTexture->_gpuView };
    }
    bind.samplers[SMP_shadowSampler] = r->shadowMap.type == TRI_BASIC_SHADOW_MAP ? in->shadowSamplerNearest : in->shadowSampler;
    bind.views[VIEW_shadowVSM0] = in->whiteView;
    bind.views[VIEW_shadowVSM1] = in->whiteView;
    for (int s = 0; s < in->shadowCount && !ctx->depthOnly && r->shadowMap.type == TRI_VSM_SHADOW_MAP; s++) {
        TriRenderTarget* map = in->shadowLights[s].shadow->map;
        if (map && map->texture && map->texture->_gpuView) bind.views[VIEW_shadowVSM0 + s] = (sg_view){ map->texture->_gpuView };
    }
    bind.samplers[SMP_vsmSampler] = in->linearSampler;
    bind.samplers[SMP_shadowRawSampler] = in->nearestSampler;
    bind.views[VIEW_boneTexture] = skinned ? tri__bone_view(in, skinned->skeleton) : in->boneView;
    bind.samplers[SMP_boneSampler] = in->nearestSampler;
    sg_apply_bindings(&bind);

    vs_params_t vs;
    memset(&vs, 0, sizeof(vs));
    TriMatrix4 modelView = tri_mat4_multiply(&camera->matrixWorldInverse, &mesh->matrixWorld);
    TriMatrix3 n3 = tri_mat3_get_normal_matrix(&modelView);
    TriMatrix4 n4 = tri_mat4_identity();
    for (int c = 0; c < 3; c++)
        for (int row = 0; row < 3; row++) n4.elements[c * 4 + row] = n3.elements[c * 3 + row];
    TriMatrix4 identity = tri_mat4_identity();
    tri__copy_mat4(vs.modelMatrix, &mesh->matrixWorld);
    tri__copy_mat4(vs.modelViewMatrix, &modelView);
    TriMatrix4 projection = tri__pass_projection(in, &camera->projectionMatrix);
    tri__copy_mat4(vs.projectionMatrix, &projection);
    tri__copy_mat4(vs.viewMatrix, &camera->matrixWorldInverse);
    tri__copy_mat4(vs.normalMatrix, &n4);
    tri__copy_mat4(vs.bindMatrix, skinned ? &skinned->bindMatrix : &identity);
    tri__copy_mat4(vs.bindMatrixInverse, skinned ? &skinned->bindMatrixInverse : &identity);
    vs.vsFlags[0] = col ? 1.0f : 0.0f;
    vs.vsFlags[1] = instanceColors ? 1.0f : 0.0f;
    sg_apply_uniforms(UB_vs_params, &SG_RANGE(vs));

    fs_material_t fm;
    memset(&fm, 0, sizeof(fm));
    TriColor emissive = tri_color_multiply_scalar(mv.emissive, mv.emissiveIntensity);
    tri__set4(fm.diffuse, mv.color.r, mv.color.g, mv.color.b, m->opacity);
    tri__set4(fm.emissive, emissive.r, emissive.g, emissive.b, 0);
    tri__set4(fm.specular, mv.specular.r, mv.specular.g, mv.specular.b, fmaxf(mv.shininess, 1e-4f));
    tri__set4(fm.pbr, mv.roughness, mv.metalness, mv.aoMapIntensity, envIntensity);
    tri__set4(fm.maps0, has[0], has[1], has[2], has[3]);
    tri__set4(fm.maps1, has[4], has[5], hasEnv ? 1.0f : 0.0f, m->alphaTest);
    tri__set4(fm.shading, mv.normalScale.x, mv.normalScale.y, m->flatShading ? 1.0f : 0.0f, (float)m->side);
    bool toScreen = ctx->toScreen;
    float toneMapping = (toScreen && m->toneMapped) ? tri__tone_mapping_id(r->toneMapping) : 0;
    bool srgbOut = tri__srgb_output(r, toScreen);
    /* three.js OPAQUE: a non-transparent, normally blended material writes alpha 1 */
    bool opaque = !m->transparent && m->blending == TRI_NORMAL_BLENDING;
    tri__set4(fm.output0, (col ? 1.0f : 0.0f) + (opaque ? 2.0f : 0.0f), toneMapping, r->toneMappingExposure, srgbOut ? 1.0f : 0.0f);
    if (ctx->scene && ctx->scene->fog.type != TRI_FOG_NONE && m->fog) {
        TriFog* f = &ctx->scene->fog;
        TriColor fc = f->color;
        if (srgbOut) fc = tri_color_rgb(tri_linear_to_srgb(fc.r), tri_linear_to_srgb(fc.g), tri_linear_to_srgb(fc.b));
        tri__set4(fm.fogColor, fc.r, fc.g, fc.b, (float)f->type);
        tri__set4(fm.fogParams, f->near, f->far, f->density, 0);
    }
    fm.fogParams[3] = envMaxLod;
    tri__set4(fm.lightMapParams, hasLightMap ? 1.0f : 0.0f, mv.lightMapIntensity, 0, 0);
    {   /* refreshTransformUniform: per-map uv transform and channel */
        TriTexture* uvMaps[7] = { mv.map, mv.normalMap, mv.roughnessMap, mv.metalnessMap, mv.aoMap, mv.emissiveMap, mv.lightMap };
        for (int i = 0; i < 7; i++) {
            float* r0 = fm.uvTransform[i * 2];
            float* r1 = fm.uvTransform[i * 2 + 1];
            TriTexture* t = uvMaps[i];
            if (!t) { tri__set4(r0, 1, 0, 0, 0); tri__set4(r1, 0, 1, 0, 0); continue; }
            if (t->matrixAutoUpdate) tri_texture_update_matrix(t);
            const float* e = t->matrix.elements;
            tri__set4(r0, e[0], e[3], e[6], t->channel == 1 ? 1.0f : 0.0f);
            tri__set4(r1, e[1], e[4], e[7], 0);
        }
    }
    if (prog->desc->uniform_blocks[UB_fs_material].stage != SG_SHADERSTAGE_NONE) sg_apply_uniforms(UB_fs_material, &SG_RANGE(fm));
    if (prog->desc->uniform_blocks[UB_fs_lights].stage != SG_SHADERSTAGE_NONE) {
        const fs_lights_t* lights = mesh->receiveShadow ? &in->lights : &in->lightsNoShadow;
        sg_apply_uniforms(UB_fs_lights, &SG_RANGE(*lights));
    }

    sg_draw(start, count, instances);
    in->info.calls++;
    if (!isLine) in->info.triangles += count / 3 * instances;
}

static void tri__draw_shader_item(TriRenderer* r, const TriRenderItem* item, const TriDrawContext* ctx) {
    TriRendererInternal* in = TRI_R(r);
    TriMesh* mesh = item->mesh;
    TriBufferGeometry* g = mesh->geometry;
    TriShaderMaterial* m = (TriShaderMaterial*)item->material;
    const TriShaderSource* src = m->shader;
    const TriCamera* camera = ctx->camera;
    if (!src) return;

    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(g, "position");
    if (!pos) {
        TRI_LOG_WARN("mesh %u: geometry has no 'position' attribute", mesh->id);
        return;
    }
    TriPipelineKey key;
    memset(&key, 0, sizeof(key));
    key.custom = src;

    /* attributes by name; a missing one reads zeros */
    sg_bindings bind = { 0 };
    sg_buffer zero = tri__zero_buffer(in, (size_t)pos->count * 16);
    for (int i = 0; i < src->attributeCount && i < 8; i++) {
        const TriShaderAttributeInfo* a = &src->attributes[i];
        if (!a->live) continue;
        TriBufferAttribute* ga = tri_buffer_geometry_get_attribute(g, a->name);
        if (ga && ga->arrayType != TRI_FLOAT32) {
            TRI_LOG_WARN("shader '%s': attribute '%s' must be Float32", src->name, a->name);
            ga = NULL;
        }
        int comps = ga ? ga->itemSize : a->components;
        key.attrFormat[i] = (uint8_t)(comps == 1 ? SG_VERTEXFORMAT_FLOAT : comps == 2 ? SG_VERTEXFORMAT_FLOAT2
                                      : comps == 3 ? SG_VERTEXFORMAT_FLOAT3 : SG_VERTEXFORMAT_FLOAT4);
        bind.vertex_buffers[i] = ga ? tri__upload_attribute(ga, false) : zero;
        if (ga && ga->meshPerAttribute > 0) key.instanceMask |= (uint8_t)(1u << i);
    }

    TriSide side = m->side;
    key.cull = (uint8_t)(side == TRI_FRONT_SIDE ? SG_CULLMODE_BACK : (side == TRI_BACK_SIDE ? SG_CULLMODE_FRONT : SG_CULLMODE_NONE));
    if (m->blending == TRI_ADDITIVE_BLENDING) key.blending = m->premultipliedAlpha ? 3 : 2;
    else if (m->blending == TRI_NORMAL_BLENDING && m->transparent) key.blending = m->premultipliedAlpha ? 4 : 1;
    key.depthCompare = (uint8_t)(m->depthTest ? SG_COMPAREFUNC_LESS_EQUAL : SG_COMPAREFUNC_ALWAYS);
    key.depthWrite = m->depthWrite ? 1 : 0;
    key.colorWrite = m->colorWrite ? 1 : 0;
    TriObjectType otype = mesh->objectType;
    bool isLine = otype == TRI_LINE_SEGMENTS || otype == TRI_LINE;
    key.primitive = (uint8_t)(otype == TRI_LINE ? SG_PRIMITIVETYPE_LINE_STRIP : (isLine ? SG_PRIMITIVETYPE_LINES : SG_PRIMITIVETYPE_TRIANGLES));
    if (isLine) key.cull = SG_CULLMODE_NONE;

    int count = pos->count;
    if (g->index) {
        bind.index_buffer = tri__upload_attribute(g->index, true);
        key.indexType = (uint8_t)(g->index->arrayType == TRI_UINT16 ? SG_INDEXTYPE_UINT16 : SG_INDEXTYPE_UINT32);
        count = g->index->count;
    } else {
        key.indexType = SG_INDEXTYPE_NONE;
    }
    int start = g->drawRange.start;
    if (g->drawRange.count >= 0 && start + g->drawRange.count < count) count = start + g->drawRange.count;
    count -= start;
    if (count <= 0) return;
    tri__pass_key(in, &key);
    key.flipY = 0; /* the vertex shader flips itself (tri_flip), see compile_shader_material.py */

    for (int i = 0; i < src->textureCount && i < TRI_MAX_SHADER_TEXTURES; i++) {
        const TriShaderTextureInfo* t = &src->textures[i];
        if (!t->live) continue;
        sg_view view;
        sg_sampler smp;
        if (!tri__texture_binding(in, m->textures[i], &view, &smp)) {
            view = t->cube ? in->cubeView : in->whiteView;
            smp = in->linearSampler;
        }
        bind.views[t->slot] = view;
        bind.samplers[t->slot] = smp;
    }

    sg_apply_pipeline(tri__get_pipeline(in, &key));
    sg_apply_bindings(&bind);

    /* built-in uniforms */
    TriMatrix4 modelView = tri_mat4_multiply(&camera->matrixWorldInverse, &mesh->matrixWorld);
    for (int i = 0; i < src->uniformCount; i++) {
        const TriShaderUniformInfo* u = &src->uniforms[i];
        if (!u->builtin || !m->uniformData[u->stage]) continue;
        uint8_t* block = m->uniformData[u->stage];
        switch (u->builtin) {
        case 1: tri__write_builtin(block, u, camera->projectionMatrix.elements, 16); break;
        case 2: tri__write_builtin(block, u, modelView.elements, 16); break;
        case 3: tri__write_builtin(block, u, mesh->matrixWorld.elements, 16); break;
        case 4: tri__write_builtin(block, u, camera->matrixWorldInverse.elements, 16); break;
        case 5: {
            TriMatrix3 n3 = tri_mat3_get_normal_matrix(&modelView);
            float n4[12] = { 0 };
            for (int c = 0; c < 3; c++)
                for (int row = 0; row < 3; row++) n4[c * 4 + row] = n3.elements[c * 3 + row];
            tri__write_builtin(block, u, n4, 12);
            break;
        }
        case 6: {
            TriVector3 cp = tri_vec3_set_from_matrix_position(&camera->matrixWorld);
            tri__write_builtin(block, u, &cp.x, 3);
            break;
        }
        case 8: {
            bool toScreen = ctx->toScreen;
            float f[4] = { (toScreen && m->toneMapped) ? tri__tone_mapping_id(r->toneMapping) : 0.0f, r->toneMappingExposure,
                           tri__srgb_output(r, toScreen) ? 1.0f : 0.0f, 0.0f };
            tri__write_builtin(block, u, f, 4);
            break;
        }
        case 7: {
            /* x: clip-space y scale; y, z: gl_FragCoord.y = y * fragCoord.y + z (bottom-left origin) */
            float f[4] = { in->pass.flipY ? -1.0f : 1.0f, in->topLeftOrigin ? -1.0f : 1.0f,
                           in->topLeftOrigin ? (float)in->pass.height : 0.0f, 0.0f };
            tri__write_builtin(block, u, f, 4);
            break;
        }
        default: break;
        }
    }
    for (int s = 0; s < 2; s++) {
        if (src->blockSize[s] && m->uniformData[s])
            sg_apply_uniforms(s, &(sg_range){ m->uniformData[s], src->blockSize[s] });
    }
    sg_draw(start, count, 1);
    in->info.calls++;
    if (!isLine) in->info.triangles += count / 3;
}

/* Writes a uniform of an internal program by name, into one block per stage. */
static void tri__set_uniform(const TriShaderSource* src, uint8_t* blocks[2], const char* name, const float* v, int floats) {
    for (int i = 0; i < src->uniformCount; i++) {
        const TriShaderUniformInfo* u = &src->uniforms[i];
        if (strcmp(u->name, name) == 0) memcpy(blocks[u->stage] + u->offset, v, sizeof(float) * (size_t)floats);
    }
}

/* renderer.textures.updateRenderTargetMipmap for cube targets. sokol has no glGenerateMipmap,
   and WebGL2 can't sample one level of a texture while rendering into another, so the levels
   ping-pong through a scratch cube: scratch[i] = box filter of target[i-1], target[i] = scratch[i].
   Sampling level i-1 bilinearly at the texel centers of level i is a 2x2 box filter. */
static void tri__generate_cube_mipmaps(TriRendererInternal* in, TriRenderTarget* rt) {
    int mips = rt->mipmapCount > TRI_MAX_TARGET_MIPS ? TRI_MAX_TARGET_MIPS : rt->mipmapCount;
    if (mips < 2 || !rt->_colorImages[0]) return;
    tri__end_pass(in);
    sg_pixel_format fmt = tri__target_color_format(rt);
    if (!rt->_scratchImage) {
        sg_image img = sg_make_image(&(sg_image_desc){ .usage.color_attachment = true, .type = SG_IMAGETYPE_CUBE,
                                                       .width = rt->width, .height = rt->height, .num_mipmaps = mips,
                                                       .pixel_format = fmt, .sample_count = 1, .label = "trident-rt-mip-scratch" });
        rt->_scratchImage = img.id;
        rt->_scratchView = tri__make_texture_view(img).id;
    }
    const TriShaderSource* src = &tri_shader_cube_mip;
    TriPipelineKey key;
    memset(&key, 0, sizeof(key));
    key.custom = src;
    key.attrFormat[0] = SG_VERTEXFORMAT_FLOAT3;
    key.cull = SG_CULLMODE_NONE;
    key.depthCompare = SG_COMPAREFUNC_ALWAYS;
    key.colorWrite = 1;
    key.indexType = SG_INDEXTYPE_NONE;
    key.colorFormat = (uint8_t)fmt;
    key.depthFormat = SG_PIXELFORMAT_NONE;
    key.sampleCount = 1;
    key.colorCount = 1;
    sg_pipeline pip = tri__get_pipeline(in, &key);
    sg_sampler smp = tri__sampler(in, TRI_LINEAR_MIPMAP_NEAREST_FILTER, TRI_LINEAR_FILTER, TRI_CLAMP_TO_EDGE_WRAPPING, TRI_CLAMP_TO_EDGE_WRAPPING, 1, true);
    uint8_t vsBlock[256] = { 0 }, fsBlock[256] = { 0 };
    uint8_t* blocks[2] = { vsBlock, fsBlock };
    for (int level = 1; level < mips; level++) {
        int size = rt->width >> level;
        if (size < 1) size = 1;
        for (int pass = 0; pass < 2; pass++) {
            /* pass 0: scratch[level] from target[level - 1]; pass 1: target[level] = scratch[level] */
            bool toScratch = pass == 0;
            sg_view srcView = { toScratch ? rt->texture->_gpuView : rt->_scratchView };
            float lod = toScratch ? (float)(level - 1) : (float)level;
            for (int face = 0; face < 6; face++) {
                sg_pass p = { 0 };
                p.action.colors[0].load_action = SG_LOADACTION_DONTCARE;
                p.attachments.colors[0] = (sg_view){ tri__target_level_view(rt, toScratch, face, level) };
                p.label = "trident-mipmaps";
                sg_begin_pass(&p);
                sg_apply_pipeline(pip);
                sg_apply_viewport(0, 0, size, size, false);
                sg_bindings bind = { 0 };
                bind.vertex_buffers[0] = in->fullscreenBuffer;
                bind.views[0] = srcView;
                bind.samplers[0] = smp;
                sg_apply_bindings(&bind);
                float flip[4] = { in->topLeftOrigin ? -1.0f : 1.0f, in->topLeftOrigin ? -1.0f : 1.0f, in->topLeftOrigin ? (float)size : 0.0f, 0 };
                float f = (float)face, sz = (float)size;
                tri__set_uniform(src, blocks, "tri_flip", flip, 4);
                tri__set_uniform(src, blocks, "face", &f, 1);
                tri__set_uniform(src, blocks, "lod", &lod, 1);
                tri__set_uniform(src, blocks, "size", &sz, 1);
                for (int st = 0; st < 2; st++)
                    if (src->blockSize[st]) sg_apply_uniforms(st, &(sg_range){ blocks[st], src->blockSize[st] });
                sg_draw(0, 3, 1);
                sg_end_pass();
            }
        }
    }
    /* the scratch cube is as big as the target: free it until the next regeneration */
    for (int i = 0; i < 6 * TRI_MAX_TARGET_MIPS; i++) {
        if (rt->_scratchLevelViews[i]) sg_destroy_view((sg_view){ rt->_scratchLevelViews[i] });
        rt->_scratchLevelViews[i] = 0;
    }
    sg_destroy_view((sg_view){ rt->_scratchView });
    sg_destroy_image((sg_image){ rt->_scratchImage });
    rt->_scratchView = rt->_scratchImage = 0;
}

/* WebGLBackground boxMesh: an environment cube (or PMREM, for blurred backgrounds) drawn
   around the camera with ShaderLib.backgroundCube. */
static void tri__draw_background_cube(TriRenderer* r, TriScene* scene, const TriCamera* camera, TriRenderTarget* envTarget,
                                      bool pmrem, const TriDrawContext* ctx) {
    TriRendererInternal* in = TRI_R(r);
    if (!in->bgMesh) {
        in->bgGeometry = tri_box_geometry_new(1, 1, 1, 1, 1, 1);
        in->bgMaterial = tri_shader_material_new(&tri_shader_background_cube);
        in->bgMaterial->side = TRI_BACK_SIDE;
        in->bgMaterial->depthTest = false;
        in->bgMaterial->depthWrite = false;
        in->bgMaterial->fog = false;
        in->bgMesh = tri_mesh_new(in->bgGeometry, in->bgMaterial);
    }
    TriShaderMaterial* m = in->bgMaterial;
    tri_shader_material_set_texture(m, "envMap", envTarget->texture);
    tri_shader_material_set_float(m, "backgroundBlurriness", scene->backgroundBlurriness);
    tri_shader_material_set_float(m, "backgroundIntensity", scene->backgroundIntensity);
    TriMatrix3 rotation = { { 1, 0, 0, 0, 1, 0, 0, 0, 1 } }; /* render target textures need no flip */
    tri_shader_material_set_mat3(m, "backgroundRotation", &rotation);
    tri_shader_material_set_float(m, "envMapMaxLod", pmrem ? (float)(envTarget->mipmapCount - 1) : 0.0f);
    m->toneMapped = envTarget->texture->colorSpace != TRI_SRGB_COLOR_SPACE;
    /* onBeforeRender: matrixWorld.copyPosition(camera.matrixWorld) */
    in->bgMesh->matrixWorld = tri_mat4_identity();
    in->bgMesh->matrixWorld.elements[12] = camera->matrixWorld.elements[12];
    in->bgMesh->matrixWorld.elements[13] = camera->matrixWorld.elements[13];
    in->bgMesh->matrixWorld.elements[14] = camera->matrixWorld.elements[14];
    TriRenderItem item = { in->bgMesh, (TriMaterial*)m, TRI_KIND_BASIC, 0, 0, 0 };
    tri__draw_item(r, &item, ctx);
}

/* Builds the cube / PMREM targets this render needs before any pass opens: they render
   with the same renderer (three.js does this while building the render list). */
static void tri__prepare_environment_object(TriRenderer* r, TriObject3D* o) {
    if (tri__is_mesh(o)) {
        TriMesh* mesh = (TriMesh*)o;
        if (mesh->material && mesh->material->materialType == TRI_MESH_STANDARD_MATERIAL) {
            TriTexture* env = ((TriMeshStandardMaterial*)mesh->material)->envMap;
            if (env) tri__environment_pmrem(r, env);
        }
    }
    for (int i = 0; i < o->childrenCount; i++) tri__prepare_environment_object(r, o->children[i]);
}

static void tri__prepare_environment(TriRenderer* r, TriScene* scene, TriRenderTarget** bgTarget, bool* bgPmrem) {
    TriRendererInternal* in = TRI_R(r);
    *bgTarget = NULL;
    *bgPmrem = false;
    /* setRenderTarget inside resets the viewport; keep the caller's */
    bool viewportSet = in->viewportSet, scissorSet = in->scissorSet;
    int viewport[4], scissor[4];
    memcpy(viewport, in->viewport, sizeof(viewport));
    memcpy(scissor, in->scissor, sizeof(scissor));
    if (scene->environment) tri__environment_pmrem(r, scene->environment);
    tri__prepare_environment_object(r, (TriObject3D*)scene);
    TriTexture* bg = scene->backgroundTexture;
    if (bg && bg->mapping == TRI_EQUIRECTANGULAR_REFLECTION_MAPPING) {
        *bgPmrem = scene->backgroundBlurriness > 0;
        *bgTarget = *bgPmrem ? tri__environment_pmrem(r, bg) : tri__environment_cube(r, bg);
    }
    in->viewportSet = viewportSet;
    in->scissorSet = scissorSet;
    memcpy(in->viewport, viewport, sizeof(viewport));
    memcpy(in->scissor, scissor, sizeof(scissor));
}

/* Background: a textured scene.background (equirectangular). Colors are drawn by
   the pass clear, like three.js. */
static void tri__draw_background(TriRenderer* r, TriScene* scene, const TriCamera* camera, bool toScreen) {
    TriRendererInternal* in = TRI_R(r);
    TriTexture* t = scene->backgroundTexture;
    sg_view view;
    sg_sampler smp;
    if (!tri__texture_binding(in, t, &view, &smp)) return;
    TriPipelineKey key;
    memset(&key, 0, sizeof(key));
    key.program = TRI_PROGRAM_BACKGROUND;
    key.cull = SG_CULLMODE_NONE;
    key.depthCompare = SG_COMPAREFUNC_ALWAYS;
    key.depthWrite = 0;
    key.colorWrite = 1;
    key.indexType = SG_INDEXTYPE_NONE;
    key.colorItemSize = 4;
    tri__pass_key(in, &key);
    sg_apply_pipeline(tri__get_pipeline(in, &key));
    sg_bindings bind = { 0 };
    bind.vertex_buffers[0] = in->fullscreenBuffer;
    bind.views[VIEW_equirectMap] = view;
    bind.samplers[SMP_equirectSampler] = smp;
    bind.views[VIEW_cubeMap] = in->cubeView;
    bind.samplers[SMP_cubeSampler] = in->linearSampler;
    sg_apply_bindings(&bind);
    /* inverse of (projection * view rotation) */
    TriMatrix4 rot = camera->matrixWorldInverse;
    rot.elements[12] = rot.elements[13] = rot.elements[14] = 0;
    TriMatrix4 projection = tri__pass_projection(in, &camera->projectionMatrix);
    TriMatrix4 vp = tri_mat4_multiply(&projection, &rot);
    bg_vs_params_t vs;
    TriMatrix4 inv = tri_mat4_invert(&vp);
    tri__copy_mat4(vs.inverseViewProjection, &inv);
    sg_apply_uniforms(UB_bg_vs_params, &SG_RANGE(vs));
    bg_fs_params_t fs;
    memset(&fs, 0, sizeof(fs));
    tri__set4(fs.bgParams, 0, scene->backgroundIntensity, 0, 0);
    bool srgbOut = toScreen && r->outputColorSpace == TRI_SRGB_COLOR_SPACE;
    tri__set4(fs.bgOutput, toScreen ? tri__tone_mapping_id(r->toneMapping) : 0, r->toneMappingExposure, srgbOut ? 1.0f : 0.0f, 0);
    sg_apply_uniforms(UB_bg_fs_params, &SG_RANGE(fs));
    sg_draw(0, 3, 1);
    in->info.calls++;
}

/* -------------------------------------------------------------------------- */
/* Shadows (three.js WebGLShadowMap, PCF)                                      */
/* -------------------------------------------------------------------------- */

static void tri__collect_casters(TriRendererInternal* in, TriObject3D* o, bool vsm) {
    if (!o->visible) return;
    /* VSM also renders receivers, so their own depth is part of the blurred distribution */
    if (tri__is_mesh(o) && (o->castShadow || (vsm && o->receiveShadow))) {
        TriMesh* mesh = (TriMesh*)o;
        if (mesh->geometry && mesh->material && mesh->material->visible) {
            TriRenderItem item = { mesh, mesh->material, TRI_KIND_DEPTH, 0, o->renderOrder, in->itemOrder++ };
            tri__push_item(&in->opaque, &in->opaqueCount, &in->opaqueCap, item);
        }
    }
    for (int i = 0; i < o->childrenCount; i++) tri__collect_casters(in, o->children[i], vsm);
}

static void tri__update_shadow_camera(TriShadowLight* sl) {
    TriLight* light = sl->light;
    TriLightShadow* shadow = sl->shadow;
    TriCamera* cam = shadow->camera;
    TriObject3D* target = light->objectType == TRI_SPOT_LIGHT ? ((TriSpotLight*)light)->target : ((TriDirectionalLight*)light)->target;
    if (light->objectType == TRI_SPOT_LIGHT && cam->objectType == TRI_PERSPECTIVE_CAMERA) {
        /* SpotLightShadow.updateMatrices */
        TriSpotLight* spot = (TriSpotLight*)light;
        TriPerspectiveCamera* pc = (TriPerspectiveCamera*)cam;
        float fov = tri_rad_to_deg(2 * spot->angle * shadow->focus);
        float aspect = shadow->mapSize.x / shadow->mapSize.y;
        float far = spot->distance > 0 ? spot->distance : pc->far;
        if (fov != pc->fov || aspect != pc->aspect || far != pc->far) {
            pc->fov = fov;
            pc->aspect = aspect;
            pc->far = far;
            tri_camera_update_projection_matrix(pc);
        }
    }
    TriVector3 lightPos = tri_vec3_set_from_matrix_position(&light->matrixWorld);
    cam->position = lightPos;
    TriVector3 t = tri__target_position(target);
    tri_object3d_look_at(cam, t.x, t.y, t.z);
    tri_object3d_update_matrix_world(cam, false);
    TriMatrix4 projScreen = tri_mat4_multiply(&cam->projectionMatrix, &cam->matrixWorldInverse);
    TriMatrix4 bias = tri_mat4_identity();
    bias.elements[0] = 0.5f; bias.elements[5] = 0.5f; bias.elements[10] = 0.5f;
    bias.elements[12] = 0.5f; bias.elements[13] = 0.5f; bias.elements[14] = 0.5f;
    shadow->matrix = tri_mat4_multiply(&bias, &projScreen);
}

static TriRenderTarget* tri__shadow_target(TriRenderTarget* rt, int w, int h, const TriRenderTargetOptions* o) {
    if (!rt) return tri_render_target_new(w, h, o);
    tri_render_target_set_size(rt, w, h);
    return rt;
}

/* WebGLShadowMap.VSMPass: blur the captured depth into (mean, std dev), vertically into
   shadow.mapPass, then horizontally into shadow.map. */
static void tri__vsm_pass(TriRenderer* r, TriLightShadow* shadow) {
    TriRendererInternal* in = TRI_R(r);
    if (!in->vsmMesh) {
        in->vsmGeometry = tri_plane_geometry_new(2, 2, 1, 1);
        in->vsmVertical = tri_shader_material_new(&tri_shader_vsm_vertical);
        in->vsmHorizontal = tri_shader_material_new(&tri_shader_vsm_horizontal);
        TriShaderMaterial* ms[2] = { in->vsmVertical, in->vsmHorizontal };
        for (int i = 0; i < 2; i++) {
            ms[i]->depthTest = false;
            ms[i]->depthWrite = false;
            ms[i]->toneMapped = false;
        }
        in->vsmMesh = tri_mesh_new(in->vsmGeometry, in->vsmVertical);
        in->vsmMesh->frustumCulled = false;
    }
    int w = shadow->map->width, h = shadow->map->height;
    TriDrawContext ctx = { shadow->camera, NULL, false, false };
    TriShaderMaterial* passes[2] = { in->vsmVertical, in->vsmHorizontal };
    TriTexture* inputs[2] = { shadow->_mapDepth->texture, shadow->mapPass->texture };
    TriRenderTarget* outputs[2] = { shadow->mapPass, shadow->map };
    for (int i = 0; i < 2; i++) {
        TriShaderMaterial* m = passes[i];
        tri_shader_material_set_texture(m, "shadow_pass", inputs[i]);
        tri_shader_material_set_vec2(m, "resolution", tri_vec2((float)w, (float)h));
        tri_shader_material_set_float(m, "radius", shadow->radius);
        tri_shader_material_set_float(m, "samples", (float)shadow->blurSamples);
        tri__begin_pass(in, outputs[i], true, tri_color_rgb(0, 0, 0), 0);
        tri__apply_viewport(in);
        TriRenderItem item = { in->vsmMesh, (TriMaterial*)m, TRI_KIND_BASIC, 0, 0, 0 };
        tri__draw_item(r, &item, &ctx);
        tri__end_pass(in);
        tri_shader_material_set_texture(m, "shadow_pass", NULL);
    }
}

static void tri__render_shadows(TriRenderer* r, TriObject3D* scene) {
    TriRendererInternal* in = TRI_R(r);
    bool update = r->shadowMap.autoUpdate || r->shadowMap.needsUpdate;
    bool vsm = r->shadowMap.type == TRI_VSM_SHADOW_MAP;
    bool pcss = r->shadowMap.type == TRI_PCSS_SHADOW_MAP;
    int wantKind = vsm ? 1 : 0;
    for (int s = 0; s < in->shadowCount; s++) {
        TriShadowLight* sl = &in->shadowLights[s];
        TriLightShadow* shadow = sl->shadow;
        int w = (int)shadow->mapSize.x, h = (int)shadow->mapSize.y;
        int mapKind = 0;
        if (shadow->map && shadow->map->options.type == TRI_HALF_FLOAT_TYPE && shadow->map->options.format == TRI_RG_FORMAT) mapKind = 1;
        if (shadow->map && mapKind != wantKind) {
            /* shadowMap.type changed: recreate the maps */
            tri_render_target_dispose(shadow->map);
            shadow->map = NULL;
        }
        if (!shadow->map) {
            /* WebGLShadowMap: shadow.camera.updateProjectionMatrix() when the map is (re)created */
            tri_camera_update_projection_matrix(shadow->camera);
        }
        if (vsm) {
            /* map / mapPass: RG half float (mean, std dev). Depth is captured into a float
               color target (1 - depth, as MeshDepthMaterial writes) that the blur reads. */
            TriRenderTargetOptions o = { 0 };
            o.type = TRI_HALF_FLOAT_TYPE;
            o.format = TRI_RG_FORMAT;
            o.noDepthBuffer = true;
            shadow->map = tri__shadow_target(shadow->map, w, h, &o);
            shadow->mapPass = tri__shadow_target(shadow->mapPass, w, h, &o);
            TriRenderTargetOptions d = { 0 };
            d.type = TRI_FLOAT_TYPE;
            d.format = TRI_RED_FORMAT;
            d.minFilter = d.magFilter = TRI_NEAREST_FILTER;
            shadow->_mapDepth = tri__shadow_target(shadow->_mapDepth, w, h, &d);
        } else if (!shadow->map) {
            /* color: 1 - depth (MeshDepthMaterial, BasicDepthPacking), for ShadowMapViewer;
               depthTexture: sampled with a comparison sampler when lighting (PCSS also reads
               it raw for the blocker search) */
            TriRenderTargetOptions o = { 0 };
            o.depthTexture = true;
            shadow->map = tri_render_target_new(w, h, &o);
        } else {
            tri_render_target_set_size(shadow->map, w, h);
        }
        tri__update_shadow_camera(sl);
        if (!update || !(shadow->autoUpdate || shadow->needsUpdate)) continue;
        shadow->needsUpdate = false;

        int savedOpaque = in->opaqueCount;
        tri__collect_casters(in, scene, vsm);
        bool savedViewportSet = in->viewportSet, savedScissorTest = in->scissorTest;
        in->viewportSet = false;
        in->scissorTest = false;
        /* the depth pass clears to far: 1 - depth = 0 in the VSM capture target */
        tri__begin_pass(in, vsm ? shadow->_mapDepth : shadow->map, true, vsm ? tri_color_rgb(0, 0, 0) : tri_color_rgb(1, 1, 1), 1);
        tri__apply_viewport(in);
        TriDrawContext ctx = { shadow->camera, NULL, true, false };
        for (int i = savedOpaque; i < in->opaqueCount; i++) tri__draw_item(r, &in->opaque[i], &ctx);
        in->opaqueCount = savedOpaque;
        tri__end_pass(in);
        if (vsm) tri__vsm_pass(r, shadow);
        in->viewportSet = savedViewportSet;
        in->scissorTest = savedScissorTest;
    }
    r->shadowMap.needsUpdate = false;

    /* shadow uniforms */
    for (int s = 0; s < in->shadowCount; s++) {
        TriLightShadow* shadow = in->shadowLights[s].shadow;
        tri__copy_mat4(in->lights.shadowMatrix[s], &shadow->matrix);
        float radius = r->shadowMap.type == TRI_BASIC_SHADOW_MAP ? 0.0f : shadow->radius;
        tri__set4(in->lights.shadowParams[s], shadow->bias, shadow->normalBias, radius, shadow->mapSize.x);
        tri__set4(in->lights.shadowParams2[s], shadow->intensity, vsm ? 1.0f : (pcss ? 2.0f : 0.0f), 0, 0);
        if (pcss) {
            /* penumbra scale: similar triangles light -> blocker -> receiver, in shadow-map uv */
            TriCamera* cam = shadow->camera;
            float maxUv = shadow->maxRadius / shadow->mapSize.x;
            if (cam->objectType == TRI_ORTHOGRAPHIC_CAMERA) {
                TriOrthographicCamera* oc = (TriOrthographicCamera*)cam;
                float width = (oc->right - oc->left) / oc->zoom;
                float scale = (oc->far - oc->near) * 2.0f * tanf(shadow->lightSize * 0.5f) / width;
                tri__set4(in->lights.pcssParams[s], scale, maxUv, 0, 0);
            } else {
                TriPerspectiveCamera* pc = (TriPerspectiveCamera*)cam;
                float scale = shadow->lightSize / (2.0f * tanf(tri_deg_to_rad(pc->fov) * 0.5f));
                tri__set4(in->lights.pcssParams[s], scale, maxUv, 1, 0);
                tri__set4(in->lights.pcssParams2[s], pc->near, pc->far, 0, 0);
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* render()                                                                    */
/* -------------------------------------------------------------------------- */

static void tri__render_scene(TriRenderer* r, void* sceneArg, void* cameraArg);

static bool tri__output_type_hdr(const TriRendererInternal* in) {
    return in->params.outputBufferType == TRI_HALF_FLOAT_TYPE || in->params.outputBufferType == TRI_FLOAT_TYPE;
}

static bool tri__has_render_pass(const TriRendererInternal* in) {
    return in->effectCount > 0 && in->effects[0]->methods == tri__render_pass_vtable();
}

void tri_renderer_set_effects(TriRenderer* r, void* const* passes, int count) {
    TriRendererInternal* in = TRI_R(r);
    if (!tri__output_type_hdr(in)) {
        TRI_LOG_ERROR("WebGLRenderer: setEffects() requires outputBufferType set to HalfFloatType or FloatType.");
        return;
    }
    tri__free(in->effects);
    in->effects = NULL;
    in->effectCount = 0;
    if (count <= 0 || !passes) return;
    in->effects = (TriPass**)tri__alloc(sizeof(TriPass*) * (size_t)count);
    for (int i = 0; i < count; i++) {
        in->effects[i] = (TriPass*)passes[i];
        if (in->effects[i]->methods == tri__output_pass_vtable())
            TRI_LOG_WARN("WebGLRenderer: OutputPass is not needed in setEffects(). Tone mapping and color space conversion are applied automatically.");
    }
    in->effectCount = count;
}

/* WebGLOutput.begin: route the scene into the HDR buffer, with tone mapping off */
static bool tri__output_begin(TriRenderer* r) {
    TriRendererInternal* in = TRI_R(r);
    if (in->compositing) return false;
    if (r->toneMapping == TRI_NO_TONE_MAPPING && in->effectCount == 0) return false;
    int w = sapp_width(), h = sapp_height();
    if (!in->outScene) {
        TriRenderTargetOptions o = { 0 };
        o.type = in->params.outputBufferType;
        o.samples = in->params.antialias ? 4 : 0;
        in->outScene = tri_render_target_new(w, h, &o);
    }
    if (in->outScene->width != w || in->outScene->height != h) tri_render_target_set_size(in->outScene, w, h);
    if (in->effectCount > 0) {
        TriRenderTargetOptions o = { 0 };
        o.type = TRI_HALF_FLOAT_TYPE;
        o.noDepthBuffer = true;
        if (!in->outA) { in->outA = tri_render_target_new(w, h, &o); in->outB = tri_render_target_new(w, h, &o); }
        if (in->outA->width != w || in->outA->height != h) {
            tri_render_target_set_size(in->outA, w, h);
            tri_render_target_set_size(in->outB, w, h);
        }
        for (int i = 0; i < in->effectCount; i++) tri_pass_set_size(in->effects[i], w, h);
    }
    if (!tri__has_render_pass(in)) tri_renderer_set_render_target(r, in->outScene);
    in->savedToneMapping = r->toneMapping;
    r->toneMapping = TRI_NO_TONE_MAPPING;
    return true;
}

/* WebGLOutput.end: effects ping-pong between outA / outB, then tone map to the screen */
static void tri__output_end(TriRenderer* r, double deltaTime) {
    TriRendererInternal* in = TRI_R(r);
    r->toneMapping = in->savedToneMapping;
    in->compositing = true;
    TriRenderTarget* readBuffer = in->outScene;
    TriRenderTarget* writeBuffer = in->outA;
    for (int i = 0; i < in->effectCount; i++) {
        TriPass* e = in->effects[i];
        if (!e->enabled) continue;
        e->renderToScreen = false;
        tri_pass_render(e, r, writeBuffer, readBuffer, deltaTime, false);
        if (e->needsSwap) {
            readBuffer = writeBuffer;
            writeBuffer = writeBuffer == in->outA ? in->outB : in->outA;
        }
    }
    if (!in->outPass) in->outPass = tri_output_pass_new();
    ((TriPass*)in->outPass)->renderToScreen = true;
    tri_pass_render(in->outPass, r, NULL, readBuffer, deltaTime, false);
    tri_renderer_set_render_target(r, NULL);
    in->compositing = false;
}

void tri_renderer_render(TriRenderer* r, void* sceneArg, void* cameraArg) {
    TriRendererInternal* in = TRI_R(r);
    bool useOutput = tri__output_type_hdr(in) && in->gfxReady && in->currentTarget == NULL && tri__output_begin(r);
    if (!(useOutput && tri__has_render_pass(in))) tri__render_scene(r, sceneArg, cameraArg);
    if (useOutput) tri__output_end(r, 0);
}

static void tri__render_scene(TriRenderer* r, void* sceneArg, void* cameraArg) {
    TriObject3D* scene = tri__as_object3d(sceneArg, "tri_renderer_render");
    TriObject3D* camObj = tri__as_object3d(cameraArg, "tri_renderer_render");
    if (!scene || !camObj) return;
    TriRendererInternal* in = TRI_R(r);
    if (!tri__is_camera(camObj)) {
        TRI_LOG_ERROR("tri_renderer_render: camera argument is not a camera");
        return;
    }
    if (!in->gfxReady) {
        TRI_LOG_ERROR("tri_renderer_render: call this from the animation loop (tri_renderer_set_animation_loop)");
        return;
    }
    TriCamera* camera = (TriCamera*)camObj;
    TriScene* sceneObj = scene->objectType == TRI_SCENE ? (TriScene*)scene : NULL;
    in->renderCount++;

    TriRenderTarget* bgTarget = NULL;
    bool bgPmrem = false;
    if (sceneObj) tri__prepare_environment(r, sceneObj, &bgTarget, &bgPmrem);

    /* update scene graph */
    if (scene->matrixWorldAutoUpdate) tri_object3d_update_matrix_world(scene, false);
    if (!camera->parent && camera->matrixWorldAutoUpdate) tri_object3d_update_matrix_world(camera, false);

    /* collect */
    in->opaqueCount = 0;
    in->transparentCount = 0;
    in->itemOrder = 0;
    in->shadowCount = 0;
    in->dirCount = in->pointCount = in->spotCount = 0;
    in->probeGrid = NULL;
    memset(&in->lights, 0, sizeof(in->lights));
    TriMatrix4 viewProj = tri_mat4_multiply(&camera->projectionMatrix, &camera->matrixWorldInverse);
    tri__project_object(r, scene, camera, &viewProj);
    tri__copy_mat4(in->lights.viewMatrixInverse, &camera->matrixWorld);
    tri__set4(in->lights.lightCounts, (float)in->dirCount, (float)in->pointCount, (float)in->spotCount, 0);
    if (in->opaqueCount > 1) qsort(in->opaque, (size_t)in->opaqueCount, sizeof(TriRenderItem), tri__cmp_opaque);
    if (in->transparentCount > 1) qsort(in->transparent, (size_t)in->transparentCount, sizeof(TriRenderItem), tri__cmp_transparent);

    /* shadow maps (each is its own pass) */
    if (in->shadowCount > 0) tri__render_shadows(r, scene);
    in->lightsNoShadow = in->lights;
    for (int i = 0; i < TRI_MAX_DIR_LIGHTS; i++) in->lightsNoShadow.dirColor[i][3] = -1;
    for (int i = 0; i < TRI_MAX_SPOT_LIGHTS; i++) in->lightsNoShadow.spotColor[i][3] = -1;

    /* open the pass for the current target */
    TriRenderTarget* target = in->currentTarget;
    bool toScreen = target == NULL;
    TriColor clearColor = in->clearColor;
    float clearAlpha = in->clearAlpha;
    if (sceneObj && sceneObj->hasBackground && !sceneObj->backgroundTexture) {
        clearColor = sceneObj->background;
        clearAlpha = 1;
    }
    bool samePass = (toScreen && in->openPass == 1) ||
                    (!toScreen && in->openPass == 2 && in->openTarget == target && in->openFace == in->currentFace && in->openMip == in->currentMip);
    if (r->autoClear || !samePass) tri__begin_pass(in, target, r->autoClear, clearColor, clearAlpha);
    tri__apply_viewport(in);

    TriDrawContext ctx = { camera, sceneObj, false, toScreen };
    if (bgTarget) tri__draw_background_cube(r, sceneObj, camera, bgTarget, bgPmrem, &ctx);
    else if (sceneObj && sceneObj->backgroundTexture) tri__draw_background(r, sceneObj, camera, toScreen);
    for (int i = 0; i < in->opaqueCount; i++) tri__draw_item(r, &in->opaque[i], &ctx);
    for (int i = 0; i < in->transparentCount; i++) tri__draw_item(r, &in->transparent[i], &ctx);

    /* textures.updateRenderTargetMipmap */
    if (target && target->texture && target->texture->generateMipmaps && target->texture->mipmapsAutoUpdate &&
        target->mipmapCount > 1 && tri__is_mipmap_filter(target->texture->minFilter)) {
        if (target->isCube) tri__generate_cube_mipmaps(in, target);
        else TRI_LOG_WARN_ONCE("mipmaps for 2D render targets are not implemented yet");
    }
    in->info.programs = in->programCount;
    in->info.pipelines = in->pipelineCount;
}

/* -------------------------------------------------------------------------- */
/* Animation loop                                                              */
/* -------------------------------------------------------------------------- */

/* three.js code renders during init (GPUComputationRenderer.init, for one); trident has no
   GPU before the animation loop starts, so such work runs at the start of the first frame. */
bool tri__renderer_defer(TriRenderer* r, void (*fn)(void* user), void* user) {
    TriRendererInternal* in = TRI_R(r);
    if (in->gfxReady) return false;
    if (in->deferredCount >= TRI_MAX_DEFERRED) {
        TRI_LOG_ERROR("too much GPU work queued before the animation loop (max %d)", TRI_MAX_DEFERRED);
        return true;
    }
    in->deferred[in->deferredCount].fn = fn;
    in->deferred[in->deferredCount].user = user;
    in->deferredCount++;
    return true;
}

void tri__renderer_cancel_deferred(TriRenderer* r, void* user) {
    TriRendererInternal* in = TRI_R(r);
    int n = 0;
    for (int i = 0; i < in->deferredCount; i++)
        if (in->deferred[i].user != user) in->deferred[n++] = in->deferred[i];
    in->deferredCount = n;
}

static void tri__renderer_frame(double timeMs) {
    TriRenderer* r = tri__renderer;
    TriRendererInternal* in = TRI_R(r);
    in->screenPassDone = false;
    in->openPass = 0;
    in->openTarget = NULL;
    in->info.calls = 0;
    in->info.triangles = 0;
    /* GPU work that ported init code asked for before the loop started */
    for (int i = 0; i < in->deferredCount; i++) in->deferred[i].fn(in->deferred[i].user);
    in->deferredCount = 0;
    if (in->loop) in->loop(timeMs, in->loopUser);
    if (in->openPass == 2) tri__end_pass(in);
    if (!in->screenPassDone) {
        /* nothing rendered to the screen this frame: still present a cleared frame */
        tri__begin_pass(in, NULL, true, in->clearColor, in->clearAlpha);
    }
    if (tri__ui_pending()) {
        /* the overlay UI goes over everything the frame drew */
        if (in->openPass != 1) tri__begin_pass_ex(in, NULL, false, false, in->clearColor, in->clearAlpha);
        tri__ui_render(in->pass.colorFormat, in->pass.depthFormat, in->pass.sampleCount, in->pass.width, in->pass.height);
    } else {
        tri__ui_end_frame();
    }
    tri__end_pass(in);
    sg_commit();
    in->info.frame++;
}

static void tri__renderer_shutdown(void) {
    TriRenderer* r = tri__renderer;
    if (!r) return;
    /* sg_shutdown() (called right after) releases every GPU resource */
    TRI_R(r)->gfxReady = false;
}

void tri_renderer_set_animation_loop(TriRenderer* r, TriAnimationCallback callback, void* user) {
    TriRendererInternal* in = TRI_R(r);
    in->loop = callback;
    in->loopUser = user;
    if (tri__app_running()) return;
    TriAppConfig config = { 0 };
    config.width = in->width;
    config.height = in->height;
    config.highDpi = in->pixelRatio > 1.0f;
    config.sampleCount = in->params.antialias ? 4 : 1;
    config.title = in->title;
    tri__app_run(&config, tri__gfx_init, tri__renderer_frame, tri__renderer_shutdown);
}

void tri_renderer_dispose(TriRenderer* r) {
    if (!r) return;
    TriRendererInternal* in = TRI_R(r);
    if (in->outScene) tri_render_target_dispose(in->outScene);
    if (in->outA) { tri_render_target_dispose(in->outA); tri_render_target_dispose(in->outB); }
    if (in->outPass) tri_pass_dispose(in->outPass);
    tri__free(in->effects);
    if (in->bgMesh) {
        tri_object3d_free(in->bgMesh);
        tri_buffer_geometry_dispose(in->bgGeometry);
        tri_material_dispose(in->bgMaterial);
    }
    if (in->vsmMesh) {
        tri_object3d_free(in->vsmMesh);
        tri_buffer_geometry_dispose(in->vsmGeometry);
        tri_material_dispose(in->vsmVertical);
        tri_material_dispose(in->vsmHorizontal);
    }
    free(in->opaque);
    free(in->transparent);
    tri__free(in);
    if (tri__renderer == r) tri__renderer = NULL;
    tri__free(r);
}
