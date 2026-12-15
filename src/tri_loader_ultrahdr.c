/* tri_loader_ultrahdr.c -- port of three.js examples/jsm/loaders/UltraHDRLoader.js (MIT).
   An UltraHDR file is an SDR JPEG plus a gain-map JPEG (found through the MPF segment) and
   gain-map metadata (XMP or ISO 21496-1). HDR = SDR boosted by the gain map. */
#include "tri_internal.h"
#include "../third_party/stb/stb_image.h"
#include <math.h>
#include <string.h>

typedef struct TriGainMapMeta {
    bool   hasVersion;
    bool   baseRenditionIsHDR;
    double gainMapMin, gainMapMax, gamma, offsetSDR, offsetHDR, hdrCapacityMin, hdrCapacityMax;
} TriGainMapMeta;

static uint32_t tri__u32(const uint8_t* p, bool le) {
    return le ? (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24)
              : ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* getAttribute('hdrgm:Name') on the XMP text; false if absent */
static bool tri__xmp_attr(const char* xmp, size_t len, const char* name, double* out, char* text, size_t textSize) {
    char key[64];
    snprintf(key, sizeof(key), "hdrgm:%s=\"", name);
    size_t klen = strlen(key);
    for (size_t i = 0; i + klen < len; i++) {
        if (memcmp(xmp + i, key, klen) == 0) {
            const char* v = xmp + i + klen;
            const char* end = memchr(v, '"', len - (size_t)(v - xmp));
            if (!end) return false;
            if (out) *out = atof(v);
            if (text && textSize) {
                size_t n = (size_t)(end - v) < textSize - 1 ? (size_t)(end - v) : textSize - 1;
                memcpy(text, v, n);
                text[n] = 0;
            }
            return true;
        }
    }
    return false;
}

static void tri__parse_xmp(const uint8_t* section, size_t len, TriGainMapMeta* m) {
    const char* xmp = (const char*)section;
    /* the container descriptor has nothing we need */
    for (size_t i = 0; i + 19 < len; i++)
        if (memcmp(xmp + i, "Container:Directory", 19) == 0) return;
    char version[32];
    if (!tri__xmp_attr(xmp, len, "Version", NULL, version, sizeof(version))) return;
    m->hasVersion = version[0] != 0;
    char base[16] = "";
    tri__xmp_attr(xmp, len, "BaseRenditionIsHDR", NULL, base, sizeof(base));
    m->baseRenditionIsHDR = strcmp(base, "True") == 0;
    if (!tri__xmp_attr(xmp, len, "GainMapMin", &m->gainMapMin, NULL, 0)) m->gainMapMin = 0.0;
    if (!tri__xmp_attr(xmp, len, "GainMapMax", &m->gainMapMax, NULL, 0)) m->gainMapMax = 1.0;
    if (!tri__xmp_attr(xmp, len, "Gamma", &m->gamma, NULL, 0)) m->gamma = 1.0;
    double v = 0;
    /* parseFloat(attr / (1 / 64)); a missing attribute gives NaN in three.js, treated as 0 here */
    m->offsetSDR = tri__xmp_attr(xmp, len, "OffsetSDR", &v, NULL, 0) ? v / (1.0 / 64) : 0.0;
    m->offsetHDR = tri__xmp_attr(xmp, len, "OffsetHDR", &v, NULL, 0) ? v / (1.0 / 64) : 0.0;
    if (!tri__xmp_attr(xmp, len, "HDRCapacityMin", &m->hdrCapacityMin, NULL, 0)) m->hdrCapacityMin = 0.0;
    if (!tri__xmp_attr(xmp, len, "HDRCapacityMax", &m->hdrCapacityMax, NULL, 0)) m->hdrCapacityMax = 1.0;
}

static void tri__parse_iso(const uint8_t* d, size_t len, TriGainMapMeta* m) {
    if (len < 5) return;
    size_t o = 4;
    uint8_t flags = d[o++];
    bool backward = (flags & 0x4) != 0, common = (flags & 0x8) != 0;
#define U32() (o + 4 <= len ? (o += 4, tri__u32(d + o - 4, false)) : 0u)
#define I32() ((int32_t)U32())
    if (common) {
        double den = U32();
        m->hdrCapacityMin = log2(U32() / den);
        m->hdrCapacityMax = log2(U32() / den);
        m->gainMapMin = I32() / den;
        m->gainMapMax = I32() / den;
        m->gamma = U32() / den;
        m->offsetSDR = I32() / den * 255.0;
        m->offsetHDR = I32() / den * 255.0;
    } else {
        double n, dd;
        n = U32(); dd = U32(); m->hdrCapacityMin = log2(n / dd);
        n = U32(); dd = U32(); m->hdrCapacityMax = log2(n / dd);
        n = I32(); dd = U32(); m->gainMapMin = n / dd;
        n = I32(); dd = U32(); m->gainMapMax = n / dd;
        n = U32(); dd = U32(); m->gamma = n / dd;
        n = I32(); dd = U32(); m->offsetSDR = n / dd * 255.0;
        n = I32(); dd = U32(); m->offsetHDR = n / dd * 255.0;
    }
#undef U32
#undef I32
    m->hasVersion = true;
    m->baseRenditionIsHDR = backward;
}

static double tri__srgb_lut[1024];
static bool tri__srgb_lut_ready;

static double tri__uhdr_srgb_to_linear(double value) {
    if (value < 10.31475) return value * 0.000303527;
    if (value < 1024) return tri__srgb_lut[(int)value];
    return pow(value * 0.003717127 + 0.0521327014, 2.4);
}

/* canvas drawImage scaling (bilinear) of an RGBA8 image */
static uint8_t* tri__resize_bilinear(const uint8_t* src, int sw, int sh, int dw, int dh) {
    uint8_t* dst = (uint8_t*)malloc((size_t)dw * (size_t)dh * 4);
    if (!dst) return NULL;
    for (int y = 0; y < dh; y++) {
        float fy = ((float)y + 0.5f) * (float)sh / (float)dh - 0.5f;
        if (fy < 0) fy = 0;
        int y0 = (int)fy, y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
        float ty = fy - (float)y0;
        for (int x = 0; x < dw; x++) {
            float fx = ((float)x + 0.5f) * (float)sw / (float)dw - 0.5f;
            if (fx < 0) fx = 0;
            int x0 = (int)fx, x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
            float tx = fx - (float)x0;
            for (int c = 0; c < 4; c++) {
                float a = src[((size_t)y0 * sw + x0) * 4 + c] * (1 - tx) + src[((size_t)y0 * sw + x1) * 4 + c] * tx;
                float b = src[((size_t)y1 * sw + x0) * 4 + c] * (1 - tx) + src[((size_t)y1 * sw + x1) * 4 + c] * tx;
                dst[((size_t)y * dw + x) * 4 + c] = (uint8_t)(a * (1 - ty) + b * ty + 0.5f);
            }
        }
    }
    return dst;
}

TriTexture* tri_ultrahdr_loader_load(const char* path) {
    size_t size = 0;
    uint8_t* bytes = (uint8_t*)tri__read_file(path, &size);
    if (!bytes) return NULL;
    TriGainMapMeta meta;
    memset(&meta, 0, sizeof(meta));
    const uint8_t* primary = NULL;
    const uint8_t* gainmap = NULL;
    size_t primarySize = 0, gainmapSize = 0;

    /* walk the JPEG markers like the original (it keeps scanning past the first image) */
    size_t offset = 0;
    while (offset + 1 < size) {
        if (bytes[offset] != 0xff) { offset++; continue; }
        uint8_t marker = bytes[offset + 1];
        if (marker == 0xd8) { offset += 2; continue; }
        if ((marker == 0xe0 || marker == 0xe1 || marker == 0xe2) && offset + 3 < size) {
            size_t segLen = ((size_t)bytes[offset + 2] << 8) | bytes[offset + 3];
            size_t segEnd = offset + 2 + segLen;
            if (segEnd > size) segEnd = size;
            const uint8_t* section = bytes + offset;
            size_t sectionLen = segEnd - offset;
            size_t sectionOffset = offset + 2;
            if (marker == 0xe1) {
                tri__parse_xmp(section, sectionLen, &meta);
            } else if (marker == 0xe2 && sectionLen > 8) {
                static const char iso[] = "urn:iso:std:iso:ts:21496:-1"; /* + NUL */
                size_t isoLen = sizeof(iso); /* includes the NUL */
                if (sectionLen >= isoLen + 2 && memcmp(section + 2, iso, isoLen) == 0) {
                    tri__parse_iso(section + 2 + isoLen, sectionLen - 2 - isoLen, &meta);
                } else {
                    const uint8_t* sd = section + 2; /* DataView(section, 2) */
                    if (sectionLen >= 2 + 6 + 4 && tri__u32(sd + 2, false) == 0x4d504600) {
                        bool le = tri__u32(sd + 6, false) == 0x49492a00;
                        size_t base = 60;
                        if (sectionLen >= 2 + base + 24) {
                            primarySize = tri__u32(sd + base, le);
                            size_t primaryOffset = tri__u32(sd + base + 4, le);
                            gainmapSize = tri__u32(sd + base + 16, le);
                            size_t gainmapOffset = tri__u32(sd + base + 20, le) + sectionOffset + 6;
                            if (primaryOffset + primarySize <= size && gainmapOffset + gainmapSize <= size) {
                                primary = bytes + primaryOffset;
                                gainmap = bytes + gainmapOffset;
                            }
                        }
                    }
                }
            }
            offset = segEnd;
            continue;
        }
        if (marker >= 0xc0 && marker <= 0xfe && marker != 0xd9 && (marker < 0xd0 || marker > 0xd7) && offset + 3 < size) {
            size_t segLen = ((size_t)bytes[offset + 2] << 8) | bytes[offset + 3];
            offset += 2 + segLen;
            continue;
        }
        offset += 2;
    }
    if (!meta.hasVersion || !primary || !gainmap) {
        TRI_LOG_ERROR("UltraHDRLoader: '%s' is not a valid UltraHDR image", path);
        free(bytes);
        return NULL;
    }
    int sw, sh, gw, gh, n;
    uint8_t* sdr = stbi_load_from_memory(primary, (int)primarySize, &sw, &sh, &n, 4);
    uint8_t* gm = stbi_load_from_memory(gainmap, (int)gainmapSize, &gw, &gh, &n, 4);
    free(bytes);
    if (!sdr || !gm || (double)sw / sh != (double)gw / gh) {
        TRI_LOG_ERROR("UltraHDRLoader: could not decode '%s'", path);
        stbi_image_free(sdr);
        stbi_image_free(gm);
        return NULL;
    }
    uint8_t* gmScaled = (gw == sw && gh == sh) ? NULL : tri__resize_bilinear(gm, gw, gh, sw, sh);
    const uint8_t* g = gmScaled ? gmScaled : gm;

    if (!tri__srgb_lut_ready) {
        for (int i = 0; i < 1024; i++) tri__srgb_lut[i] = pow(i * 0.003717127 + 0.0521327014, 2.4);
        tri__srgb_lut_ready = true;
    }
    /* HDR recovery; 1.8 instead of 2 compensates the approximated sRGB table (three.js) */
    double maxDisplayBoost = pow(1.8, meta.hdrCapacityMax * 0.5);
    double unclamped = (log2(maxDisplayBoost) - meta.hdrCapacityMin) / (meta.hdrCapacityMax - meta.hdrCapacityMin);
    double weight = unclamped < 0 ? 0 : (unclamped > 1 ? 1 : unclamped);
    double invGamma = 1.0 / meta.gamma;
    bool gammaOne = meta.gamma == 1.0;
    size_t count = (size_t)sw * (size_t)sh * 4;
    uint16_t* hdr = (uint16_t*)tri__alloc(count * sizeof(uint16_t));
    for (size_t i = 0; i < count; i += 4) {
        for (int c = 0; c < 3; c++) {
            double sdrValue = sdr[i + c];
            double gainValue = g[i + c] * 0.00392156862745098;
            double logRecovery = gammaOne ? gainValue : pow(gainValue, invGamma);
            double logBoost = meta.gainMapMin + (meta.gainMapMax - meta.gainMapMin) * logRecovery;
            double hdrValue = (sdrValue + meta.offsetSDR) * (logBoost * weight == 0.0 ? 1.0 : pow(2, logBoost * weight)) - meta.offsetHDR;
            double lin = tri__uhdr_srgb_to_linear(hdrValue);
            if (lin < 0) lin = 0;
            if (lin > 65504) lin = 65504;
            hdr[i + c] = tri__f32_to_f16((float)lin);
        }
        hdr[i + 3] = 15360; /* 1.0 */
    }
    free(gmScaled);
    stbi_image_free(sdr);
    stbi_image_free(gm);

    /* DataTexture(..., RGBAFormat, HalfFloatType, UVMapping, ClampToEdge, ClampToEdge,
       LinearFilter, LinearMipMapLinearFilter, 1, LinearSRGBColorSpace); generateMipmaps, flipY */
    TriTexture* t = tri__texture_new();
    t->type = TRI_HALF_FLOAT_TYPE;
    t->colorSpace = TRI_LINEAR_SRGB_COLOR_SPACE;
    t->magFilter = TRI_LINEAR_FILTER;
    t->minFilter = TRI_LINEAR_MIPMAP_LINEAR_FILTER;
    t->generateMipmaps = true;
    t->flipY = true;
    t->image.width = sw;
    t->image.height = sh;
    t->image.data = hdr;
    snprintf(t->name, sizeof(t->name), "%s", path);
    return t;
}
