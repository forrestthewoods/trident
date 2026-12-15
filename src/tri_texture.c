/* tri_texture.c -- Texture, DataTexture, TextureLoader, RGBELoader and render targets
   (CPU side; the renderer creates the GPU objects lazily). Defaults follow three.js. */
#include "tri_internal.h"

#define STBI_NO_STDIO
#include "../third_party/stb/stb_image.h"
#include "../third_party/libwebp/src/webp/decode.h"

/* -------------------------------------------------------------------------- */
/* Half floats                                                                 */
/* -------------------------------------------------------------------------- */

uint16_t tri__f32_to_f16(float value) {
    union { float f; uint32_t u; } v = { value };
    uint32_t x = v.u;
    uint32_t sign = (x >> 16) & 0x8000u;
    int32_t exp = (int32_t)((x >> 23) & 0xff) - 127 + 15;
    uint32_t mant = x & 0x7fffffu;
    if (((x >> 23) & 0xff) == 0xff) return (uint16_t)(sign | 0x7c00u | (mant ? 0x200u : 0)); /* inf/nan */
    if (exp >= 31) return (uint16_t)(sign | 0x7c00u);  /* overflow -> inf */
    if (exp <= 0) {
        if (exp < -10) return (uint16_t)sign;          /* underflow -> 0 */
        mant |= 0x800000u;
        uint32_t shift = (uint32_t)(14 - exp);
        uint32_t half = mant >> shift;
        uint32_t rem = mant & ((1u << shift) - 1);
        uint32_t mid = 1u << (shift - 1);
        if (rem > mid || (rem == mid && (half & 1))) half++;
        return (uint16_t)(sign | half);
    }
    uint32_t half = sign | ((uint32_t)exp << 10) | (mant >> 13);
    uint32_t rem = mant & 0x1fffu;
    if (rem > 0x1000u || (rem == 0x1000u && (half & 1))) half++; /* round to nearest even */
    return (uint16_t)half;
}

float tri__f16_to_f32(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1fu;
    uint32_t mant = h & 0x3ffu;
    uint32_t bits;
    if (exp == 0) {
        if (mant == 0) bits = sign;
        else {
            exp = 127 - 15 + 1;
            while (!(mant & 0x400u)) { mant <<= 1; exp--; }
            mant &= 0x3ffu;
            bits = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7f800000u | (mant << 13);
    } else {
        bits = sign | ((exp - 15 + 127) << 23) | (mant << 13);
    }
    union { uint32_t u; float f; } v = { bits };
    return v.f;
}

/* -------------------------------------------------------------------------- */
/* Texture                                                                     */
/* -------------------------------------------------------------------------- */

int tri__texture_channels(TriPixelFormat format) {
    switch (format) {
    case TRI_RED_FORMAT: return 1;
    case TRI_RG_FORMAT: return 2;
    case TRI_DEPTH_FORMAT: return 1;
    case TRI_RGBA_FORMAT:
    default: return 4;
    }
}

size_t tri__texel_size(const TriTexture* t) {
    size_t comp = t->type == TRI_FLOAT_TYPE ? 4 : (t->type == TRI_HALF_FLOAT_TYPE ? 2 : 1);
    return comp * (size_t)tri__texture_channels(t->format);
}

TriTexture* tri__texture_new(void) {
    TriTexture* t = (TriTexture*)tri__alloc(sizeof(TriTexture));
    t->_magic = TRI_MAGIC_TEXTURE;
    t->id = tri__next_id();
    t->format = TRI_RGBA_FORMAT;
    t->type = TRI_UNSIGNED_BYTE_TYPE;
    t->colorSpace = TRI_NO_COLOR_SPACE;
    t->mapping = TRI_UV_MAPPING;
    t->wrapS = TRI_CLAMP_TO_EDGE_WRAPPING;
    t->wrapT = TRI_CLAMP_TO_EDGE_WRAPPING;
    t->wrapR = TRI_CLAMP_TO_EDGE_WRAPPING;
    t->magFilter = TRI_LINEAR_FILTER;
    t->minFilter = TRI_LINEAR_MIPMAP_LINEAR_FILTER;
    t->anisotropy = 1;
    t->generateMipmaps = true;
    t->mipmapsAutoUpdate = true;
    t->flipY = true;
    t->version = 1;
    t->repeat = tri_vec2(1, 1);
    t->matrixAutoUpdate = true;
    tri_texture_update_matrix(t);
    return t;
}

/* three.js Matrix3.setUvTransform */
void tri_texture_update_matrix(TriTexture* t) {
    float c = cosf(t->rotation), s = sinf(t->rotation);
    float sx = t->repeat.x, sy = t->repeat.y, cx = t->center.x, cy = t->center.y;
    float* e = t->matrix.elements; /* column-major */
    e[0] = sx * c;  e[3] = sx * s; e[6] = -sx * (c * cx + s * cy) + cx + t->offset.x;
    e[1] = -sy * s; e[4] = sy * c; e[7] = -sy * (-s * cx + c * cy) + cy + t->offset.y;
    e[2] = 0;       e[5] = 0;      e[8] = 1;
}

TriTexture* tri_data_texture_new(const void* data, int width, int height, TriPixelFormat format, TriTextureDataType type) {
    TriTexture* t = tri__texture_new();
    t->format = format;
    t->type = type;
    /* DataTexture defaults */
    t->magFilter = TRI_NEAREST_FILTER;
    t->minFilter = TRI_NEAREST_FILTER;
    t->generateMipmaps = false;
    t->flipY = false;
    t->image.width = width;
    t->image.height = height;
    size_t bytes = tri__texel_size(t) * (size_t)width * (size_t)height;
    t->image.data = tri__alloc(bytes > 0 ? bytes : 1);
    if (data && bytes) memcpy(t->image.data, data, bytes);
    return t;
}

TriTexture* tri_data3d_texture_new(const void* data, int width, int height, int depth, TriPixelFormat format, TriTextureDataType type) {
    TriTexture* t = tri__texture_new();
    t->format = format;
    t->type = type;
    t->isData3DTexture = true;
    /* Data3DTexture defaults */
    t->magFilter = TRI_NEAREST_FILTER;
    t->minFilter = TRI_NEAREST_FILTER;
    t->wrapR = TRI_CLAMP_TO_EDGE_WRAPPING;
    t->generateMipmaps = false;
    t->flipY = false;
    t->image.width = width;
    t->image.height = height;
    t->image.depth = depth;
    size_t bytes = tri__texel_size(t) * (size_t)width * (size_t)height * (size_t)(depth > 0 ? depth : 1);
    t->image.data = tri__alloc(bytes > 0 ? bytes : 1);
    if (data && bytes) memcpy(t->image.data, data, bytes);
    return t;
}

TriTexture* tri_texture_loader_load_memory(const void* bytes, size_t size) {
    if (!bytes || size == 0 || size > 0x7fffffff) return NULL;
    int w = 0, h = 0, n = 0;
    const uint8_t* b = (const uint8_t*)bytes;
    if (size >= 12 && memcmp(b, "RIFF", 4) == 0 && memcmp(b + 8, "WEBP", 4) == 0) {
        /* WebP (lossy, lossless, alpha) through libwebp's decoder; animations decode the first frame */
        uint8_t* rgba = WebPDecodeRGBA(b, size, &w, &h);
        if (!rgba) {
            TRI_LOG_ERROR("TextureLoader: could not decode WebP image");
            return NULL;
        }
        TriTexture* t = tri__texture_new();
        size_t total = (size_t)w * (size_t)h * 4;
        t->image.data = tri__alloc(total);
        memcpy(t->image.data, rgba, total);
        WebPFree(rgba);
        t->image.width = w;
        t->image.height = h;
        return t;
    }
    stbi_uc* pixels = stbi_load_from_memory((const stbi_uc*)bytes, (int)size, &w, &h, &n, 4);
    if (!pixels) {
        TRI_LOG_ERROR("TextureLoader: could not decode image (%s)", stbi_failure_reason());
        return NULL;
    }
    TriTexture* t = tri__texture_new();
    size_t total = (size_t)w * (size_t)h * 4;
    t->image.data = tri__alloc(total);
    memcpy(t->image.data, pixels, total);
    stbi_image_free(pixels);
    t->image.width = w;
    t->image.height = h;
    return t;
}

TriTexture* tri_texture_loader_load(const char* path) {
    size_t size = 0;
    void* data = tri__read_file(path, &size);
    if (!data) return NULL;
    TriTexture* t = tri_texture_loader_load_memory(data, size);
    free(data);
    if (t) snprintf(t->name, sizeof(t->name), "%s", path);
    return t;
}

TriTexture* tri_rgbe_loader_load(const char* path) {
    size_t size = 0;
    void* data = tri__read_file(path, &size);
    if (!data) return NULL;
    int w = 0, h = 0, n = 0;
    float* pixels = stbi_loadf_from_memory((const stbi_uc*)data, (int)size, &w, &h, &n, 4);
    free(data);
    if (!pixels) {
        TRI_LOG_ERROR("RGBELoader: could not decode '%s' (%s)", path, stbi_failure_reason());
        return NULL;
    }
    TriTexture* t = tri__texture_new();
    t->type = TRI_HALF_FLOAT_TYPE;
    t->colorSpace = TRI_LINEAR_SRGB_COLOR_SPACE;
    /* HDRLoader defaults: linear filtering, no mipmaps, flipY */
    t->minFilter = TRI_LINEAR_FILTER;
    t->magFilter = TRI_LINEAR_FILTER;
    t->generateMipmaps = false;
    t->flipY = true;
    t->image.width = w;
    t->image.height = h;
    size_t count = (size_t)w * (size_t)h * 4;
    uint16_t* half = (uint16_t*)tri__alloc(count * sizeof(uint16_t));
    for (size_t i = 0; i < count; i++) half[i] = tri__f32_to_f16((i & 3) == 3 ? 1.0f : pixels[i]);
    stbi_image_free(pixels);
    t->image.data = half;
    snprintf(t->name, sizeof(t->name), "%s", path);
    return t;
}

TriTexture* tri_texture_clone(const TriTexture* src) {
    if (!src || src->_magic != TRI_MAGIC_TEXTURE || src->_renderTarget) return NULL;
    TriTexture* t = tri__texture_new();
    uint32_t id = t->id;
    *t = *src;
    t->id = id;
    t->_gpuImage = t->_gpuView = t->_gpuSampler = 0;
    t->_gpuVersion = 0;
    t->_env = NULL;
    size_t bytes = tri__texel_size(src) * (size_t)src->image.width * (size_t)src->image.height *
                   (size_t)(src->image.depth > 1 ? src->image.depth : 1);
    t->image.data = NULL;
    if (src->image.data && bytes) {
        t->image.data = tri__alloc(bytes);
        memcpy(t->image.data, src->image.data, bytes);
    }
    t->needsUpdate = true;
    return t;
}

void tri_texture_dispose(TriTexture* t) {
    if (!t || t->_magic != TRI_MAGIC_TEXTURE) return;
    if (t->_renderTarget) {
        TRI_LOG_ERROR("tri_texture_dispose: dispose the render target instead");
        return;
    }
    tri__environment_release(t);
    tri__renderer_release_texture(t);
    tri__free(t->image.data);
    t->_magic = 0;
    tri__free(t);
}

/* -------------------------------------------------------------------------- */
/* Render targets                                                              */
/* -------------------------------------------------------------------------- */

static int tri__target_mip_count(const TriRenderTarget* rt) {
    if (rt->options.mipmapCount > 0) return rt->options.mipmapCount;
    if (!rt->options.generateMipmaps) return 1;
    int size = rt->width > rt->height ? rt->width : rt->height, n = 1;
    while (size > 1) { size >>= 1; n++; }
    return n;
}

TriRenderTarget* tri_cube_render_target_new(int size, const TriRenderTargetOptions* options) {
    TriRenderTargetOptions o = { 0 };
    if (options) o = *options;
    o.count = 1;
    TriRenderTarget* rt = tri_render_target_new(size, size, &o);
    rt->isCube = true;
    rt->texture->mapping = TRI_CUBE_REFLECTION_MAPPING;
    return rt;
}

TriRenderTarget* tri_render_target_new(int width, int height, const TriRenderTargetOptions* options) {
    TriRenderTarget* rt = (TriRenderTarget*)tri__alloc(sizeof(TriRenderTarget));
    rt->_magic = TRI_MAGIC_TARGET;
    rt->width = width > 0 ? width : 1;
    rt->height = height > 0 ? height : 1;
    TriRenderTargetOptions o = { 0 };
    if (options) o = *options;
    if (!o.type) o.type = TRI_UNSIGNED_BYTE_TYPE;
    if (!o.format) o.format = TRI_RGBA_FORMAT;
    if (!o.minFilter) o.minFilter = TRI_LINEAR_FILTER;
    if (!o.magFilter) o.magFilter = TRI_LINEAR_FILTER;
    if (!o.wrapS) o.wrapS = TRI_CLAMP_TO_EDGE_WRAPPING;
    if (!o.wrapT) o.wrapT = TRI_CLAMP_TO_EDGE_WRAPPING;
    o.depthBuffer = !o.noDepthBuffer;
    if (o.count <= 0) o.count = 1;
    if (o.count > 4) o.count = 4;
    rt->options = o;
    for (int i = 0; i < o.count; i++) {
        TriTexture* t = tri__texture_new();
        t->type = o.type;
        t->format = o.format;
        t->minFilter = o.minFilter;
        t->magFilter = o.magFilter;
        t->wrapS = o.wrapS;
        t->wrapT = o.wrapT;
        t->generateMipmaps = o.generateMipmaps;
        t->colorSpace = o.colorSpace;
        t->flipY = false;
        t->image.width = rt->width;
        t->image.height = rt->height;
        t->_renderTarget = rt;
        rt->textures[i] = t;
    }
    rt->texture = rt->textures[0];
    if (o.depthTexture) {
        TriTexture* d = tri__texture_new();
        d->format = TRI_DEPTH_FORMAT;
        d->type = TRI_FLOAT_TYPE;
        d->minFilter = TRI_NEAREST_FILTER;
        d->magFilter = TRI_NEAREST_FILTER;
        d->generateMipmaps = false;
        d->flipY = false;
        d->image.width = rt->width;
        d->image.height = rt->height;
        d->_renderTarget = rt;
        d->_depthTexture = 1;
        rt->depthTexture = d;
    }
    rt->viewport.x = 0;
    rt->viewport.y = 0;
    rt->viewport.z = rt->width;
    rt->viewport.w = rt->height;
    rt->mipmapCount = tri__target_mip_count(rt);
    return rt;
}

void tri_render_target_set_size(TriRenderTarget* rt, int width, int height) {
    if (!rt) return;
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    if (rt->width == width && rt->height == height) return;
    rt->width = width;
    rt->height = height;
    for (int i = 0; i < 4; i++) {
        if (rt->textures[i]) { rt->textures[i]->image.width = width; rt->textures[i]->image.height = height; }
    }
    if (rt->depthTexture) { rt->depthTexture->image.width = width; rt->depthTexture->image.height = height; }
    rt->viewport.x = 0;
    rt->viewport.y = 0;
    rt->viewport.z = width;
    rt->viewport.w = height;
    rt->mipmapCount = tri__target_mip_count(rt);
    /* GPU images are re-created by the renderer when it sees the new size */
}

void tri_render_target_dispose(TriRenderTarget* rt) {
    if (!rt || rt->_magic != TRI_MAGIC_TARGET) return;
    tri__renderer_release_render_target(rt);
    for (int i = 0; i < 4; i++) {
        if (rt->textures[i]) { rt->textures[i]->_magic = 0; tri__free(rt->textures[i]); }
    }
    if (rt->depthTexture) { rt->depthTexture->_magic = 0; tri__free(rt->depthTexture); }
    rt->_magic = 0;
    tri__free(rt);
}

/* -------------------------------------------------------------------------- */
/* Fog                                                                         */
/* -------------------------------------------------------------------------- */

TriFog tri_fog(uint32_t hex, float near, float far) {
    TriFog f = { TRI_FOG_LINEAR, tri_color_hex(hex), near, far, 0.00025f };
    return f;
}

TriFog tri_fog_exp2(uint32_t hex, float density) {
    TriFog f = { TRI_FOG_EXP2, tri_color_hex(hex), 1, 1000, density };
    return f;
}
