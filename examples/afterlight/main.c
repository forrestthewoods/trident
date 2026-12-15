/*
    afterlight -- the Piscine des Ormes pool hall from Afterlight, rendered by trident.

    Afterlight is a web demo whose author lets anyone reuse its content. This example uses that
    content only (its generated scene, materials, textures and baked light); all code here is
    trident's own. tools/afterlight/ fetches and packs the content:
      - scene.bin: Afterlight's 238 mesh batches (3.7M vertices) with their materials, exported
        once from the running demo and packed by tools/afterlight/pack_scene.py.
      - light/volume.rgba: the baked probe grid (light arriving from 6 directions at every
        0.29 m), turned into per-vertex irradiance at load.
      - surface/, art/, ...: the material textures.

    On top: Afterlight's evening sun with PCSS soft shadows (cached), HDR output with auto
    exposure, capsule walking. Desktop: click, WASD, mouse, Space, Esc. Phones and tablets: left
    thumb moves, right thumb looks, buttons jump and open the menu.
    URL knobs: ui=0 hides the overlay; pose=x,y,z,yaw,pitch starts walking there; fx=0 no effects.
*/
#include "trident.h"
#include "post.glsl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#define PI 3.14159265358979323846f
#define GRAVITY 30.0f
#define STEPS_PER_FRAME 5
#define SUN_INTENSITY 15.8f

typedef enum Mode { MODE_TITLE, MODE_PLAYING, MODE_PAUSED } Mode;

static TriRenderer* renderer;
static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriPointerLockControls* controls;
static TriDirectionalLight* sun;
static TriOctree* worldOctree;
static TriGroup* level;
static TriTimer timer;
static TriAutoExposurePass* autoExposure;
static TriUnrealBloomPass* bloom;
static bool contentMissing;
/* the final image pass (post.glsl): sun shafts, lens, tone mapping, grain */
static bool usePost = true;
static TriRenderTarget* sceneTarget;
static TriShaderMaterial* postMaterial;
static TriAutoExposurePass* eye;
/* temporal anti-aliasing: two history targets (ping-pong), the last frame's view-projection */
static TriShaderMaterial* taaMaterial;
static TriFullScreenQuad* taaQuad;
static TriRenderTarget* history[2];
static int historyIndex;
static bool historyValid;
static TriMatrix4 prevViewProj;
static bool useTaa = true;
static unsigned taaFrame;   /* meters the HDR scene; the post pass applies it */
static TriFullScreenQuad* postQuad;
static TriRenderTarget* fogTarget;        /* sun shafts at half resolution */
static TriShaderMaterial* fogMaterial;
static TriFullScreenQuad* fogQuad;
static float postTime;

static Mode mode = MODE_TITLE;
static bool showUi = true;
static TriCapsule player;
static TriVector3 playerVelocity;
static bool playerOnFloor;
static double titleTime;
static float exposureEV = 0;
static float sunStrength = 2.0f;   /* with the post pass; Afterlight's radiance times this */
static bool resumeHovered;
static bool posed;   /* pose= URL knob: hold still for screenshots */
/* bench=1: fly a fixed 20 s loop through the hall, measure frame times from 5 s to 25 s and
   show them on screen. The same path can be flown on Afterlight's own page (README). */
#define BENCH_WARMUP 5.0
#define BENCH_LENGTH 20.0
static bool bench;
static double benchStart = -1, benchLast;
static float benchFrames[4096];
static int benchCount;
static char benchResult[160];

/* -------------------------------------------------------------------------- */
/* Keyboard                                                                    */
/* -------------------------------------------------------------------------- */

#define MAX_KEYS 32
static struct { char code[24]; bool down; } keyStates[MAX_KEYS];
static int keyCount;

static void set_key(const char* code, bool down) {
    if (!code || !code[0]) return;
    for (int i = 0; i < keyCount; i++)
        if (strcmp(keyStates[i].code, code) == 0) { keyStates[i].down = down; return; }
    if (keyCount == MAX_KEYS) return;
    snprintf(keyStates[keyCount].code, sizeof(keyStates[keyCount].code), "%s", code);
    keyStates[keyCount++].down = down;
}

static bool key(const char* code) {
    for (int i = 0; i < keyCount; i++)
        if (strcmp(keyStates[i].code, code) == 0) return keyStates[i].down;
    return false;
}

/* -------------------------------------------------------------------------- */
/* Touch: a move stick under the left thumb, look-drag under the right         */
/* -------------------------------------------------------------------------- */

static struct {
    bool  active;              /* a touch has been seen: show the touch UI, skip pointer lock */
    int   stickId, lookId;     /* pointerId of each finger, 0 = none */
    float stickX, stickY;      /* where the stick finger went down */
    float moveX, moveY;        /* stick deflection, -1..1 (y up = forward) */
    float lookX, lookY;        /* last position of the look finger */
    bool  jump;
} touch;

#define STICK_RADIUS 56.0f

static void touch_buttons(float W, float H, float* jx, float* jy, float* mx, float* my) {
    *jx = W - 96; *jy = H - 120;     /* jump: bottom right */
    *mx = W - 64; *my = 20;          /* menu: top right */
}

static bool in_circle(float x, float y, float cx, float cy, float r) {
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

static void look_by(float dx, float dy) {
    /* PointerLockControls-style yaw / pitch on a YXZ camera */
    camera->rotation.y -= dx * 0.0045f;
    camera->rotation.x -= dy * 0.0045f;
    if (camera->rotation.x > PI * 0.49f) camera->rotation.x = PI * 0.49f;
    if (camera->rotation.x < -PI * 0.49f) camera->rotation.x = -PI * 0.49f;
}

static void reset_player(void);
static void enter_playing(void);

static bool touch_event(const TriEvent* e) {
    if (e->pointerId <= 0) return false;   /* the mouse */
    float W = (float)tri_window_inner_width(), H = (float)tri_window_inner_height();
    touch.active = true;
    float jx, jy, mx, my;
    touch_buttons(W, H, &jx, &jy, &mx, &my);
    if (e->type == TRI_EVENT_POINTER_DOWN) {
        if (mode == MODE_TITLE) { reset_player(); mode = MODE_PLAYING; return true; }
        if (mode == MODE_PAUSED) return false;  /* the menu UI handles it */
        if (in_circle(e->clientX, e->clientY, mx + 22, my + 22, 30)) { mode = MODE_PAUSED; return true; }
        if (in_circle(e->clientX, e->clientY, jx + 40, jy + 40, 48)) { touch.jump = true; return true; }
        if (e->clientX < W * 0.5f && !touch.stickId) {
            touch.stickId = e->pointerId;
            touch.stickX = e->clientX; touch.stickY = e->clientY;
            touch.moveX = touch.moveY = 0;
        } else if (!touch.lookId) {
            touch.lookId = e->pointerId;
            touch.lookX = e->clientX; touch.lookY = e->clientY;
        }
    } else if (e->type == TRI_EVENT_POINTER_MOVE) {
        if (e->pointerId == touch.stickId) {
            float dx = (e->clientX - touch.stickX) / STICK_RADIUS, dy = (e->clientY - touch.stickY) / STICK_RADIUS;
            float len = sqrtf(dx * dx + dy * dy);
            if (len > 1) { dx /= len; dy /= len; }
            touch.moveX = dx; touch.moveY = -dy;
        } else if (e->pointerId == touch.lookId && mode == MODE_PLAYING) {
            look_by(e->clientX - touch.lookX, e->clientY - touch.lookY);
            touch.lookX = e->clientX; touch.lookY = e->clientY;
        }
    } else if (e->type == TRI_EVENT_POINTER_UP) {
        if (e->pointerId == touch.stickId) { touch.stickId = 0; touch.moveX = touch.moveY = 0; }
        if (e->pointerId == touch.lookId) touch.lookId = 0;
        touch.jump = false;
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* Content: Afterlight's scene, materials and baked probe grid                 */
/* -------------------------------------------------------------------------- */

/* scene.bin, written by tools/afterlight/pack_scene.py (see its docstring) */
typedef struct PackMaterial {
    char     name[32], map[64], normalMap[64];
    float    color[3], roughness, metalness, size, bump, opacity, alphaTest, pad, emissive[3], emissiveIntensity;
    uint32_t side, flags;          /* flags: 1 transparent, 2 depthWrite, 4 repeat */
} PackMaterial;
typedef struct PackBatch {
    char     sector[16];
    uint32_t material, flags, vertexCount, indexCount;   /* flags: 1 casts shadow, 2 baked, 4 outside */
    float    wet, bboxMin[3], bboxMax[3], uvMin[2], uvMax[2];
    uint32_t position, normal, uv, color, index;         /* byte offsets into the blob */
} PackBatch;
typedef struct PackBlocker { float x, z, width, depth, rotationY, minY, maxY; } PackBlocker;

/* The probe grid: 92 x 52 x 173 probes, 0.29 m apart. Each probe stores the light arriving
   from six directions (+x -x +y -y +z -z), as sqrt-encoded RGB, tiled 2 x 3 per z slice. */
#define GRID_X 92
#define GRID_Y 52
#define GRID_Z 173
static const float GRID_ORIGIN[3] = { -14.95f, -2.91f, -31.9f };
#define GRID_STEP 0.29f
/* probe value 2*rgb^2 is in the bake's units; irradiance = this scale times that */
#define IRRADIANCE_SCALE (4.0f * PI)
static float* probes;        /* [z][y][x][side][rgb], decoded */
static uint8_t* probeValid;  /* probes buried in walls are black: skipped when blending */
static float outsideIrradiance[6][3];
static float giScale = 0.9f;
static float giTint[3] = { 0.55f, 1.0f, 2.0f };   /* Afterlight's shadows read bluer than the bake: 8-view stats, 2026-12-15 */
static bool useVertexColors = true;
static float roofShade = 0.45f;
static const char* colorParam;   /* gi= URL knob, for checking the baked light against the sun */ /* the yard is outside the grid: one ambient cube for it */

static bool load_probes(void) {
    size_t size = 0;
    uint8_t* v = (uint8_t*)tri_file_loader_load("afterlight/light/volume.rgba", &size);
    if (!v || size != (size_t)GRID_X * 2 * GRID_Y * 3 * GRID_Z * 4) { tri_file_free(v); return false; }
    size_t n = (size_t)GRID_X * GRID_Y * GRID_Z;
    probes = (float*)malloc(n * 18 * sizeof(float));
    probeValid = (uint8_t*)calloc(n, 1);
    float lut[256];
    for (int i = 0; i < 256; i++) { float f = i / 255.0f; lut[i] = 2.0f * f * f; }
    for (int z = 0; z < GRID_Z; z++)
        for (int y = 0; y < GRID_Y; y++)
            for (int x = 0; x < GRID_X; x++) {
                size_t p = ((size_t)z * GRID_Y + y) * GRID_X + x;
                float sum = 0;
                for (int side = 0; side < 6; side++) {
                    int tx = x + (side % 2) * GRID_X, ty = y + (side / 2) * GRID_Y;
                    const uint8_t* src = v + (((size_t)z * GRID_Y * 3 + ty) * GRID_X * 2 + tx) * 4;
                    for (int c = 0; c < 3; c++) { probes[p * 18 + side * 3 + c] = lut[src[c]]; sum += src[c]; }
                }
                probeValid[p] = sum > 0;
            }
    tri_file_free(v);
    return true;
}

/* Irradiance at a point for a normal: trilinear blend of the eight surrounding probes, each
   evaluated as an ambient cube (the light from the three sides the normal faces, weighted by
   the squared normal components). Probes inside walls are left out of the blend. */
static void probe_irradiance(const float p[3], const float n[3], float out[3]) {
    float q[3];
    for (int a = 0; a < 3; a++) q[a] = (p[a] + n[a] * 0.12f - GRID_ORIGIN[a]) / GRID_STEP;
    const int dims[3] = { GRID_X, GRID_Y, GRID_Z };
    bool inside = true;
    for (int a = 0; a < 3; a++) {
        if (q[a] < -1.0f || q[a] > dims[a]) inside = false;
        q[a] = fminf(fmaxf(q[a], 0.0f), dims[a] - 1.001f);
    }
    float w2[3] = { n[0] * n[0], n[1] * n[1], n[2] * n[2] };
    int sideOf[3] = { n[0] >= 0 ? 0 : 1, n[1] >= 0 ? 2 : 3, n[2] >= 0 ? 4 : 5 };
    if (!inside) {
        for (int c = 0; c < 3; c++)
            out[c] = IRRADIANCE_SCALE * (w2[0] * outsideIrradiance[sideOf[0]][c] + w2[1] * outsideIrradiance[sideOf[1]][c] + w2[2] * outsideIrradiance[sideOf[2]][c]);
        return;
    }
    int i0[3]; float f[3];
    for (int a = 0; a < 3; a++) { i0[a] = (int)q[a]; f[a] = q[a] - i0[a]; }
    float acc[3] = { 0, 0, 0 }, wsum = 0;
    for (int k = 0; k < 8; k++) {
        int x = i0[0] + (k & 1), y = i0[1] + ((k >> 1) & 1), z = i0[2] + (k >> 2);
        size_t pi = ((size_t)z * GRID_Y + y) * GRID_X + x;
        if (!probeValid[pi]) continue;
        float w = ((k & 1) ? f[0] : 1 - f[0]) * (((k >> 1) & 1) ? f[1] : 1 - f[1]) * ((k >> 2) ? f[2] : 1 - f[2]);
        const float* pr = probes + pi * 18;
        for (int c = 0; c < 3; c++)
            acc[c] += w * (w2[0] * pr[sideOf[0] * 3 + c] + w2[1] * pr[sideOf[1] * 3 + c] + w2[2] * pr[sideOf[2] * 3 + c]);
        wsum += w;
    }
    for (int c = 0; c < 3; c++) out[c] = wsum > 1e-6f ? IRRADIANCE_SCALE * acc[c] / wsum : 0.0f;
}

/* Per-pixel GI: the probes as a three.js LightProbeGrid. Each probe's six-sided ambient cube
   becomes the nine L2 spherical harmonics coefficients that reproduce it best (least squares
   over the sphere; the fit is linear, so one 9x6 matrix serves every probe). Probes buried in
   walls take the average of their valid neighbors, so the filter doesn't pull in black. */
static bool usePerPixelGI = true;
static TriLightProbeGrid* probeGrid;

static void cube_to_sh_matrix(float P[9][6]) {
    double BtB[9][18] = { { 0 } }, BtA[9][6] = { { 0 } };
    const int N = 4096;
    for (int i = 0; i < N; i++) {   /* Fibonacci sphere */
        double y = 1.0 - (i + 0.5) * 2.0 / N, r = sqrt(1.0 - y * y), phi = i * 2.399963229728653;
        double x = cos(phi) * r, z = sin(phi) * r;
        /* the shader's basis, scale factors included */
        double b[9] = { 0.886227, 1.023328 * y, 1.023328 * z, 1.023328 * x, 0.858086 * x * y, 0.858086 * y * z,
                        0.743125 * z * z - 0.247708, 0.858086 * x * z, 0.429043 * (x * x - y * y) };
        double a[6] = { x > 0 ? x * x : 0, x < 0 ? x * x : 0, y > 0 ? y * y : 0, y < 0 ? y * y : 0, z > 0 ? z * z : 0, z < 0 ? z * z : 0 };
        for (int j = 0; j < 9; j++) {
            for (int k = 0; k < 9; k++) BtB[j][k] += b[j] * b[k];
            for (int k = 0; k < 6; k++) BtA[j][k] += b[j] * a[k];
        }
    }
    for (int j = 0; j < 9; j++) BtB[j][9 + j] = 1;   /* Gauss-Jordan inverse */
    for (int c = 0; c < 9; c++) {
        int piv = c;
        for (int r = c + 1; r < 9; r++) if (fabs(BtB[r][c]) > fabs(BtB[piv][c])) piv = r;
        for (int k = 0; k < 18; k++) { double t = BtB[c][k]; BtB[c][k] = BtB[piv][k]; BtB[piv][k] = t; }
        double d = BtB[c][c];
        for (int k = 0; k < 18; k++) BtB[c][k] /= d;
        for (int r = 0; r < 9; r++) {
            if (r == c) continue;
            double f = BtB[r][c];
            for (int k = 0; k < 18; k++) BtB[r][k] -= f * BtB[c][k];
        }
    }
    for (int j = 0; j < 9; j++)
        for (int k = 0; k < 6; k++) {
            double acc = 0;
            for (int m = 0; m < 9; m++) acc += BtB[j][9 + m] * BtA[m][k];
            P[j][k] = (float)acc;
        }
}

static void build_probe_grid(void) {
    size_t n = (size_t)GRID_X * GRID_Y * GRID_Z;
    /* fill buried probes from their neighbors, a few rings deep */
    uint8_t* valid = (uint8_t*)malloc(n);
    memcpy(valid, probeValid, n);
    float* cube = (float*)malloc(n * 18 * sizeof(float));
    memcpy(cube, probes, n * 18 * sizeof(float));
    for (int pass = 0; pass < 3; pass++) {
        uint8_t* next = (uint8_t*)malloc(n);
        memcpy(next, valid, n);
        for (int z = 0; z < GRID_Z; z++)
            for (int y = 0; y < GRID_Y; y++)
                for (int x = 0; x < GRID_X; x++) {
                    size_t p = ((size_t)z * GRID_Y + y) * GRID_X + x;
                    if (valid[p]) continue;
                    float acc[18] = { 0 }; int count = 0;
                    for (int dz = -1; dz <= 1; dz++)
                        for (int dy = -1; dy <= 1; dy++)
                            for (int dx = -1; dx <= 1; dx++) {
                                int xx = x + dx, yy = y + dy, zz = z + dz;
                                if (xx < 0 || yy < 0 || zz < 0 || xx >= GRID_X || yy >= GRID_Y || zz >= GRID_Z) continue;
                                size_t q = ((size_t)zz * GRID_Y + yy) * GRID_X + xx;
                                if (!valid[q]) continue;
                                for (int k = 0; k < 18; k++) acc[k] += cube[q * 18 + k];
                                count++;
                            }
                    if (!count) continue;
                    for (int k = 0; k < 18; k++) cube[p * 18 + k] = acc[k] / count;
                    next[p] = 1;
                }
        free(valid);
        valid = next;
    }
    free(valid);
    float P[9][6];
    cube_to_sh_matrix(P);
    float* sh = (float*)malloc(n * 27 * sizeof(float));
    const float scale = IRRADIANCE_SCALE * giScale;
    for (size_t p = 0; p < n; p++)
        for (int j = 0; j < 9; j++)
            for (int c = 0; c < 3; c++) {
                float acc = 0;
                for (int k = 0; k < 6; k++) acc += P[j][k] * cube[p * 18 + k * 3 + c];
                sh[p * 27 + j * 3 + c] = acc * scale * giTint[c];
            }
    free(cube);
    probeGrid = tri_light_probe_grid_new(GRID_X * GRID_STEP, GRID_Y * GRID_STEP, GRID_Z * GRID_STEP, GRID_X, GRID_Y, GRID_Z);
    /* probe (0,0,0) sits at GRID_ORIGIN, half a cell inside the volume */
    probeGrid->position = tri_vec3(GRID_ORIGIN[0] + (GRID_X - 1) * GRID_STEP * 0.5f,
                                   GRID_ORIGIN[1] + (GRID_Y - 1) * GRID_STEP * 0.5f,
                                   GRID_ORIGIN[2] + (GRID_Z - 1) * GRID_STEP * 0.5f);
    tri_light_probe_grid_update_bounding_box(probeGrid);
    tri_light_probe_grid_set_coefficients(probeGrid, sh);
    free(sh);
}

/* true when the grid lights this point (the shader's test: half a cell along the normal) */
static bool in_probe_grid(const float p[3], const float nrm[3]) {
    const int dims[3] = { GRID_X, GRID_Y, GRID_Z };
    for (int a = 0; a < 3; a++) {
        float lo = GRID_ORIGIN[a] - GRID_STEP * 0.5f, hi = lo + dims[a] * GRID_STEP;
        float q = p[a] + nrm[a] * GRID_STEP * 0.5f;
        if (q < lo - GRID_STEP * 0.01f || q > hi + GRID_STEP * 0.01f) return false;
    }
    return true;
}

/* average of the grid's top layer, standing in for the yard's own probes */
static void estimate_outside(void) {
    double acc[6][3] = { { 0 } }; int count = 0;
    int y = GRID_Y - 2;
    for (int z = 0; z < GRID_Z; z++)
        for (int x = 0; x < GRID_X; x++) {
            size_t p = ((size_t)z * GRID_Y + y) * GRID_X + x;
            if (!probeValid[p]) continue;
            for (int s = 0; s < 6; s++) for (int c = 0; c < 3; c++) acc[s][c] += probes[p * 18 + s * 3 + c];
            count++;
        }
    for (int s = 0; s < 6; s++) for (int c = 0; c < 3; c++) outsideIrradiance[s][c] = count ? (float)(acc[s][c] / count) * 2.0f : 0.1f;
}

static uint16_t float_to_half(float f) {
    uint32_t x; memcpy(&x, &f, 4);
    uint32_t sign = (x >> 16) & 0x8000; int e = (int)((x >> 23) & 0xff) - 127 + 15; uint32_t m = x & 0x7fffff;
    if (e <= 0) return (uint16_t)sign;
    if (e >= 31) return (uint16_t)(sign | 0x7bff);
    return (uint16_t)(sign | ((uint32_t)e << 10) | (m >> 13));
}

/* sections are stored byte-plane shuffled */
static void unshuffle(const uint8_t* src, void* dst, size_t count, int width) {
    uint8_t* d = (uint8_t*)dst;
    for (int k = 0; k < width; k++) {
        const uint8_t* plane = src + (size_t)k * count;
        for (size_t i = 0; i < count; i++) d[i * width + k] = plane[i];
    }
}

#define MAX_TEXTURES 160
static struct { char path[64]; TriTexture* texture; } textureCache[MAX_TEXTURES];
static int textureCount;

/* The window glass textures are grime masks (black = clear, or a hole in a broken pane).
   trident reads them as the pane's color and coverage: grey grime, mostly see-through. */
static TriTexture* glass_texture(TriTexture* mask, bool broken) {
    int w = mask->image.width, h = mask->image.height;
    const uint8_t* src = (const uint8_t*)mask->image.data;
    uint8_t* px = (uint8_t*)malloc((size_t)w * h * 4);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        float l = (src[i * 4] + src[i * 4 + 1] + src[i * 4 + 2]) / (3.0f * 255.0f);
        float a = broken && l < 0.03f ? 0.0f : fminf(1.0f, 0.10f + 0.85f * l);
        uint8_t g = (uint8_t)(150 + 105 * l);
        px[i * 4 + 0] = g; px[i * 4 + 1] = g; px[i * 4 + 2] = (uint8_t)(g * 0.94f);
        px[i * 4 + 3] = (uint8_t)(a * 255.0f + 0.5f);
    }
    TriTexture* t = tri_data_texture_new(px, w, h, TRI_RGBA_FORMAT, TRI_UNSIGNED_BYTE_TYPE);
    free(px);
    t->generateMipmaps = true;
    t->minFilter = TRI_LINEAR_MIPMAP_LINEAR_FILTER;
    t->magFilter = TRI_LINEAR_FILTER;
    t->needsUpdate = true;
    tri_texture_dispose(mask);
    return t;
}

/* Phones: Afterlight's textures decode to about 900 MB with mipmaps, past what iOS Safari lets
   one tab use, so narrow screens cap them at 512 px, about 50 MB (texmax= knob; 0 = full size). */
static int textureMaxSize = 0;
static void shrink_texture(TriTexture* t, int maxSize) {
    if (maxSize <= 0 || t->type != TRI_UNSIGNED_BYTE_TYPE || t->isData3DTexture) return;
    while (t->image.width > maxSize || t->image.height > maxSize) {
        int w = t->image.width, h = t->image.height;
        int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        const uint8_t* src = (const uint8_t*)t->image.data;
        uint8_t* dst = (uint8_t*)malloc((size_t)nw * nh * 4);
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++)
                for (int c = 0; c < 4; c++) {
                    int x0 = x * 2 < w ? x * 2 : w - 1, x1 = x * 2 + 1 < w ? x * 2 + 1 : w - 1;
                    int y0 = y * 2 < h ? y * 2 : h - 1, y1 = y * 2 + 1 < h ? y * 2 + 1 : h - 1;
                    int sum = src[((size_t)y0 * w + x0) * 4 + c] + src[((size_t)y0 * w + x1) * 4 + c] +
                              src[((size_t)y1 * w + x0) * 4 + c] + src[((size_t)y1 * w + x1) * 4 + c];
                    dst[((size_t)y * nw + x) * 4 + c] = (uint8_t)((sum + 2) / 4);
                }
        free(t->image.data);
        t->image.data = dst;
        t->image.width = nw;
        t->image.height = nh;
    }
}

/* Once a texture is on the GPU its pixels are not needed in memory any more (three.js users
   drop texture.image in onUpdate for the same reason). trident's images are malloc'd. */
static void release_uploaded_texture(TriTexture* t) {
    if (t && t->image.data && t->_gpuImage && t->_gpuVersion == t->version && !t->needsUpdate) {
        free(t->image.data);
        t->image.data = NULL;
    }
}

static TriTexture* get_texture(const char* path, bool color) {
    if (!path[0]) return NULL;
    for (int i = 0; i < textureCount; i++)
        if (strcmp(textureCache[i].path, path) == 0) return textureCache[i].texture;
    char full[128];
    snprintf(full, sizeof(full), "afterlight%s", path);
    TriTexture* t = tri_texture_loader_load(full);
    if (t) shrink_texture(t, textureMaxSize);
    if (t && strncmp(path, "/surface/glass", 14) == 0) t = glass_texture(t, strstr(path, "break") != NULL);
    if (t) {
        t->wrapS = t->wrapT = TRI_REPEAT_WRAPPING;
        t->colorSpace = color ? TRI_SRGB_COLOR_SPACE : TRI_NO_COLOR_SPACE;
        t->anisotropy = 4;
    }
    if (textureCount < MAX_TEXTURES) {
        snprintf(textureCache[textureCount].path, sizeof(textureCache[textureCount].path), "%s", path);
        textureCache[textureCount++].texture = t;
    }
    return t;
}

static TriMeshStandardMaterial* make_material(const PackMaterial* pm) {
    TriMeshStandardMaterial* m = tri_mesh_standard_material_new();
    m->map = get_texture(pm->map, true);
    m->normalMap = get_texture(pm->normalMap, false);
    m->color = tri_color_rgb(pm->color[0], pm->color[1], pm->color[2]);
    if (m->map && colorParam && atoi(colorParam) == 0) m->color = tri_color_rgb(1, 1, 1);
    m->vertexColors = useVertexColors;   /* per-vertex tint */
    m->roughness = pm->roughness;
    m->metalness = pm->metalness;
    m->normalScale = tri_vec2(pm->bump, pm->bump);
    m->side = pm->side == 2 ? TRI_DOUBLE_SIDE : (pm->side == 1 ? TRI_BACK_SIDE : TRI_FRONT_SIDE);
    m->transparent = (pm->flags & 1) != 0;
    m->depthWrite = (pm->flags & 2) != 0;
    m->opacity = pm->opacity;
    m->alphaTest = pm->alphaTest;
    m->emissive = tri_color_rgb(pm->emissive[0], pm->emissive[1], pm->emissive[2]);
    m->emissiveIntensity = pm->emissiveIntensity;
    if (strncmp(pm->map, "/surface/glass", 14) == 0) {
        /* dusty glass scatters the low sun: a warm glow on the grime */
        m->emissive = tri_color_rgb(1.0f, 0.78f, 0.52f);
        m->emissiveIntensity = 0.35f;
        m->roughness = 0.3f;
    }
    return m;
}

static PackBlocker* blockers;
static int blockerCount;
static TriBufferGeometry** batchGeometries;
static PackBatch* batchInfo;
static int batchCount;

/* scene.bin is about 100 MB. Phones cannot afford it in memory next to the meshes built from
   it, so the web build reads it from the in-memory file system a piece at a time; native
   builds load it whole. */
typedef struct SceneFile { uint8_t* data; FILE* file; size_t base; } SceneFile;

static bool scene_read(SceneFile* sf, size_t offset, void* dst, size_t bytes) {
    if (sf->data) { memcpy(dst, sf->data + sf->base + offset, bytes); return true; }
    return fseek(sf->file, (long)(sf->base + offset), SEEK_SET) == 0 && fread(dst, 1, bytes, sf->file) == bytes;
}

/* unshuffle() straight from the file: count elements of width bytes, stored plane by plane */
static void scene_unshuffle(SceneFile* sf, size_t offset, void* dst, size_t count, int width) {
    uint8_t* tmp = (uint8_t*)malloc(count * (size_t)width);
    if (!scene_read(sf, offset, tmp, count * (size_t)width)) memset(tmp, 0, count * (size_t)width);
    unshuffle(tmp, dst, count, width);
    free(tmp);
}

static bool load_scene(void) {
    SceneFile sf = { 0 };
    uint8_t head[16];
#ifdef __EMSCRIPTEN__
    sf.file = fopen("afterlight/scene.bin", "rb");
    if (!sf.file || fread(head, 1, 16, sf.file) != 16) { if (sf.file) fclose(sf.file); return false; }
#else
    size_t size = 0;
    sf.data = (uint8_t*)tri_file_loader_load("afterlight/scene.bin", &size);
    if (!sf.data || size < 16) { tri_file_free(sf.data); return false; }
    memcpy(head, sf.data, 16);
#endif
    if (memcmp(head, "TSP2", 4) != 0) { tri_file_free(sf.data); if (sf.file) fclose(sf.file); return false; }
    uint32_t counts[3];
    memcpy(counts, head + 4, sizeof(counts));
    PackMaterial* mats = (PackMaterial*)malloc(sizeof(PackMaterial) * (counts[0] ? counts[0] : 1));
    scene_read(&sf, 16, mats, counts[0] * sizeof(PackMaterial));
    batchCount = (int)counts[1];
    batchInfo = (PackBatch*)malloc(sizeof(PackBatch) * batchCount);
    scene_read(&sf, 16 + counts[0] * sizeof(PackMaterial), batchInfo, sizeof(PackBatch) * batchCount);
    blockerCount = (int)counts[2];
    blockers = (PackBlocker*)malloc(sizeof(PackBlocker) * (blockerCount ? blockerCount : 1));
    size_t headBytes = 16 + counts[0] * sizeof(PackMaterial) + counts[1] * sizeof(PackBatch);
    scene_read(&sf, headBytes, blockers, sizeof(PackBlocker) * blockerCount);
    headBytes += sizeof(PackBlocker) * blockerCount;
    headBytes = (headBytes + 3) & ~(size_t)3;
    sf.base = headBytes;   /* batch offsets count from the blob */

    /* one material per (material, wetness). With the final pass on, glossy and wet materials
       tell it how much they mirror through their alpha (NoBlending keeps the alpha as written):
       [0.5, 1) mirror everywhere, r = (1 - a) * 2; [0.25, 0.5) wet in puddles, r = (0.5 - a) * 4 */
    TriMeshStandardMaterial** materials = (TriMeshStandardMaterial**)calloc(counts[0] * 4, sizeof(*materials));
    batchGeometries = (TriBufferGeometry**)calloc(batchCount, sizeof(*batchGeometries));
    for (int bi = 0; bi < batchCount; bi++) {
        const PackBatch* b = &batchInfo[bi];
        const PackMaterial* pm = &mats[b->material];
        int wet = b->wet > 3 ? 3 : (int)b->wet;
        if (!usePost) wet = 0;
        int mi = (int)b->material * 4 + wet;
        if (!materials[mi]) {
            TriMeshStandardMaterial* m = make_material(pm);
            materials[mi] = m;
            if (wet == 3) {   /* the deep end's standing water: black, glossy, opaque */
                m->color = tri_color_rgb(0.012f, 0.016f, 0.014f);
                m->roughness = 0.05f;
                m->transparent = false;
                m->depthWrite = true;
            }
            if (usePost && !m->transparent && m->alphaTest == 0) {
                float gloss = 1.0f - fminf(fmaxf((m->roughness - 0.1f) / 0.32f, 0.0f), 1.0f);
                gloss = gloss * gloss * (3.0f - 2.0f * gloss);
                if (wet == 1 || wet == 2) { m->opacity = 0.5f - 0.7f * 0.25f; m->blending = TRI_NO_BLENDING; }
                else if (gloss > 0.05f) { m->opacity = 1.0f - gloss * 0.5f; m->blending = TRI_NO_BLENDING; }
            }
        }
        /* a few decal textures are drawn by Afterlight at runtime and aren't content files */
        if (pm->map[0] && !materials[mi]->map) continue;
        size_t n = b->vertexCount;
        int16_t* qpos = (int16_t*)malloc(n * 6);
        scene_unshuffle(&sf, b->position, qpos, n * 3, 2);
        int8_t* nrm = (int8_t*)malloc(n * 4);
        scene_unshuffle(&sf, b->normal, nrm, n * 4, 1);
        int16_t* quv = (int16_t*)malloc(n * 4);
        scene_unshuffle(&sf, b->uv, quv, n * 2, 2);
        uint8_t* col = (uint8_t*)malloc(n * 4);
        scene_unshuffle(&sf, b->color, col, n * 4, 1);
        uint32_t* idx = (uint32_t*)malloc(b->indexCount * 4);
        scene_unshuffle(&sf, b->index, idx, b->indexCount, 4);
        for (uint32_t i = 1; i < b->indexCount; i++) idx[i] += idx[i - 1];

        /* the roof's underside: Afterlight shows it as dark, weathered boards; with our probe light
           its pale ceiling texture glowed green-white, so it is toned down (knob roof=, 1 = as stored) */
        bool roofBatch = !strcmp(pm->name, "ceiling") || !strcmp(pm->name, "paneRoof") || !strcmp(pm->name, "roofLeach");
        float* pos = (float*)malloc(n * 12);
        float* uv = (float*)malloc(n * 8);
        uint16_t* irr = (uint16_t*)malloc(n * 8);
        const float uvScale = 1.0f;   /* uvs are already in texture repeats (meters / material size) */
        for (size_t i = 0; i < n; i++) {
            float nn[3];
            for (int a = 0; a < 3; a++) {
                pos[i * 3 + a] = b->bboxMin[a] + (qpos[i * 3 + a] + 32768.0f) / 65535.0f * (b->bboxMax[a] - b->bboxMin[a]);
                nn[a] = nrm[i * 4 + a] / 127.0f;
            }
            for (int a = 0; a < 2; a++)
                uv[i * 2 + a] = (b->uvMin[a] + (quv[i * 2 + a] + 32768.0f) / 65535.0f * (b->uvMax[a] - b->uvMin[a])) * uvScale;
            /* tint: stored as sqrt, back to linear; alpha carries the contact factor */
            float contact = col[i * 4 + 3] / 255.0f;
            for (int c = 0; c < 3; c++) { float t = col[i * 4 + c] / 255.0f; col[i * 4 + c] = (uint8_t)(t * t * 255.0f + 0.5f); }
            col[i * 4 + 3] = 255;
            if (roofBatch)
                for (int c = 0; c < 3; c++) col[i * 4 + c] = (uint8_t)(col[i * 4 + c] * roofShade + 0.5f);
            float e[3] = { 0, 0, 0 };
            float occlusion = (1.0f - 0.45f * contact) * giScale;
            if (usePerPixelGI && in_probe_grid(&pos[i * 3], nn)) {
                /* the grid lights it per pixel; contact occlusion darkens the tint instead */
                float k = 1.0f - 0.35f * contact;
                for (int c = 0; c < 3; c++) col[i * 4 + c] = (uint8_t)(col[i * 4 + c] * k + 0.5f);
            } else {
                probe_irradiance(&pos[i * 3], nn, e);
            }
            for (int c = 0; c < 3; c++) irr[i * 4 + c] = float_to_half(e[c] * occlusion * giTint[c]);
            irr[i * 4 + 3] = 0;
        }
        TriBufferGeometry* g = tri_buffer_geometry_new();
        tri_buffer_geometry_set_attribute(g, "position", tri_buffer_attribute_new(pos, (int)n, 3));
        TriBufferAttribute* na = tri_buffer_attribute_new_typed(nrm, TRI_INT8, (int)n, 4, true);
        tri_buffer_geometry_set_attribute(g, "normal", na);
        tri_buffer_geometry_set_attribute(g, "uv", tri_buffer_attribute_new(uv, (int)n, 2));
        tri_buffer_geometry_set_attribute(g, "color", tri_buffer_attribute_new_typed(col, TRI_UINT8, (int)n, 4, true));
        tri_buffer_geometry_set_attribute(g, "irradiance", tri_buffer_attribute_new_typed(irr, TRI_FLOAT16, (int)n, 4, false));
        tri_buffer_geometry_set_index(g, tri_index_attribute_new(idx, (int)b->indexCount));
        TriMesh* mesh = tri_mesh_new(g, materials[mi]);
        mesh->castShadow = (b->flags & 1) != 0;
        mesh->receiveShadow = true;
        tri_object3d_add(level, mesh);
        batchGeometries[bi] = g;
        free(qpos); free(nrm); free(quv); free(col); free(idx); free(pos); free(uv); free(irr);
    }
    free(materials);
    free(mats);
    tri_file_free(sf.data);
    if (sf.file) fclose(sf.file);
#ifdef __EMSCRIPTEN__
    /* the web build streamed these into memory; the meshes have their own copies now */
    remove("afterlight/scene.bin");
    remove("afterlight/light/volume.rgba");
#endif
    return true;
}

static void build_lights(void) {
    /* Afterlight's low evening sun through the west windows: radiance (15.8, 8.29, 3.48) */
    sun = tri_directional_light_new(0xffffff, SUN_INTENSITY * sunStrength);
    sun->color = tri_color_rgb(1.0f, 8.29f / 15.8f, 3.48f / 15.8f);   /* linear, not an sRGB hex */
    TriVector3 dir = tri_vec3_normalize(tri_vec3(-0.8686f, 0.2885f, -0.4029f));
    sun->position = tri_vec3_add(tri_vec3(-4.5f, 0, 0), tri_vec3_multiply_scalar(dir, 45.0f));
    sun->target->position = tri_vec3(-4.5f, 0, 0);
    sun->castShadow = true;
    TriOrthographicCamera* sc = (TriOrthographicCamera*)sun->shadow->camera;
    sc->left = -26; sc->right = 26; sc->top = 22; sc->bottom = -22;
    sc->near = 5; sc->far = 100;
    sun->shadow->mapSize = tri_vec2(4096, 4096);
    sun->shadow->bias = -0.0004f;
    sun->shadow->normalBias = 0.02f;
    sun->shadow->lightSize = 0.02f;
    sun->shadow->maxRadius = 16;
    sun->shadow->autoUpdate = false;   /* static scene: rendered once, and when the sun changes */
    sun->shadow->needsUpdate = true;
    tri_object3d_add(scene, sun);
    tri_object3d_add(scene, sun->target);
}

/* Collision: Afterlight's wall boxes, plus every walkable-facing triangle of the building
   (floors, steps, the basin) so the capsule can stand and climb. */
static void build_collision(void) {
    worldOctree = tri_octree_new();
    for (int i = 0; i < blockerCount; i++) {
        const PackBlocker* k = &blockers[i];
        float c = cosf(k->rotationY), s = sinf(k->rotationY);
        float hx = k->width * 0.5f, hz = k->depth * 0.5f;
        TriVector3 v[8];
        for (int j = 0; j < 8; j++) {
            float lx = (j & 1) ? hx : -hx, lz = (j & 2) ? hz : -hz;
            /* three.js rotation about y: x' = x c + z s, z' = -x s + z c */
            v[j] = tri_vec3(k->x + lx * c + lz * s, (j & 4) ? k->maxY : k->minY, k->z - lx * s + lz * c);
        }
        static const int faces[6][4] = { { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 } };
        for (int f = 0; f < 6; f++) {
            tri_octree_add_triangle(worldOctree, v[faces[f][0]], v[faces[f][1]], v[faces[f][2]]);
            tri_octree_add_triangle(worldOctree, v[faces[f][0]], v[faces[f][2]], v[faces[f][3]]);
        }
    }
    for (int bi = 0; bi < batchCount; bi++) {
        const PackBatch* b = &batchInfo[bi];
        if (b->flags & 4) continue;  /* the yard */
        TriBufferGeometry* g = batchGeometries[bi];
        if (!g) continue;
        TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(g, "position");
        const float* p = (const float*)pos->array;
        TriBufferAttribute* index = g->index;
        for (int t = 0; t + 2 < index->count; t += 3) {
            uint32_t ia, ib, ic;
            if (index->arrayType == TRI_UINT16) { const uint16_t* x = (const uint16_t*)index->array; ia = x[t]; ib = x[t + 1]; ic = x[t + 2]; }
            else { const uint32_t* x = (const uint32_t*)index->array; ia = x[t]; ib = x[t + 1]; ic = x[t + 2]; }
            TriVector3 A = tri_vec3(p[ia * 3], p[ia * 3 + 1], p[ia * 3 + 2]);
            TriVector3 B = tri_vec3(p[ib * 3], p[ib * 3 + 1], p[ib * 3 + 2]);
            TriVector3 C = tri_vec3(p[ic * 3], p[ic * 3 + 1], p[ic * 3 + 2]);
            TriVector3 nrm = tri_vec3_cross(tri_vec3_sub(B, A), tri_vec3_sub(C, A));
            float len = tri_vec3_length(nrm);
            if (len < 0.02f) continue;          /* area < 0.01 m^2: debris, not floor */
            if (fabsf(nrm.y / len) < 0.7f) continue;  /* walls come from the boxes */
            tri_octree_add_triangle(worldOctree, A, B, C);
        }
    }
    tri_octree_build(worldOctree);
}

/* -------------------------------------------------------------------------- */
/* Player                                                                      */
/* -------------------------------------------------------------------------- */

static void reset_player(void) {
    player = tri_capsule(tri_vec3(-12.5f, 0.35f, 15.0f), tri_vec3(-12.5f, 1.6f, 15.0f), 0.35f);
    playerVelocity = tri_vec3(0, 0, 0);
    camera->position = player.end;
    camera->rotation = tri_euler(-0.05f, 0, 0, TRI_EULER_YXZ);
}

static void player_collisions(void) {
    TriOctreeResult result = tri_octree_capsule_intersect(worldOctree, player);
    playerOnFloor = false;
    if (result.hit) {
        playerOnFloor = result.normal.y > 0.15f;
        if (!playerOnFloor)
            playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, result.normal, -tri_vec3_dot(result.normal, playerVelocity));
        if (result.depth >= 1e-10f) tri_capsule_translate(&player, tri_vec3_multiply_scalar(result.normal, result.depth));
    }
}

static void update_player(float dt) {
    float damping = expf(-4.0f * dt) - 1;
    if (!playerOnFloor) {
        playerVelocity.y -= GRAVITY * dt;
        damping *= 0.1f;
    }
    playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, playerVelocity, damping);
    tri_capsule_translate(&player, tri_vec3_multiply_scalar(playerVelocity, dt));
    player_collisions();
    camera->position = player.end;
}

static void player_controls(float dt) {
    float speed = (playerOnFloor ? 25.0f : 8.0f) * (key("ShiftLeft") || key("ShiftRight") ? 1.8f : 1.0f);
    float speedDelta = dt * speed;
    TriVector3 fwd = tri_object3d_get_world_direction(camera);
    fwd.y = 0;
    fwd = tri_vec3_normalize(fwd);
    TriVector3 side = tri_vec3_cross(fwd, camera->up);
    float f = 0, s = 0;
    if (key("KeyW") || key("ArrowUp")) f += 1;
    if (key("KeyS") || key("ArrowDown")) f -= 1;
    if (key("KeyA") || key("ArrowLeft")) s -= 1;
    if (key("KeyD") || key("ArrowRight")) s += 1;
    f += touch.moveY; s += touch.moveX;
    playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, fwd, f * speedDelta);
    playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, side, s * speedDelta);
    if ((key("Space") || touch.jump) && playerOnFloor) playerVelocity.y = 9;
}

static void title_camera(double t) {
    float s = (float)(t * 0.05);
    float z = 8.0f - 16.0f * (0.5f + 0.5f * sinf(s));
    camera->position = tri_vec3(-12.0f + 1.0f * sinf(s * 1.3f), 2.2f + 0.5f * sinf(s * 0.7f), z + 4.0f);
    tri_object3d_look_at(camera, -2.0f, 1.2f, z - 6.0f);
}

/* -------------------------------------------------------------------------- */
/* Overlay UI                                                                  */
/* -------------------------------------------------------------------------- */

static void draw_touch_ui(float W, float H) {
    float jx, jy, mx, my;
    touch_buttons(W, H, &jx, &jy, &mx, &my);
    if (touch.stickId) {
        tri_ui_rect(touch.stickX - STICK_RADIUS, touch.stickY - STICK_RADIUS, STICK_RADIUS * 2, STICK_RADIUS * 2, STICK_RADIUS, 0xffffff, 0.12f);
        float kx = touch.stickX + touch.moveX * STICK_RADIUS, ky = touch.stickY - touch.moveY * STICK_RADIUS;
        tri_ui_rect(kx - 22, ky - 22, 44, 44, 22, 0xffffff, 0.45f);
    } else {
        tri_ui_text(24, H - 44, 14, 0xffffff, 0.55f, "drag here to walk");
        tri_ui_text_aligned(0, H - 44, W - 140, 14, TRI_UI_ALIGN_RIGHT, 0xffffff, 0.55f, "drag here to look");
    }
    tri_ui_rect(jx, jy, 80, 80, 40, 0xffffff, touch.jump ? 0.45f : 0.2f);
    tri_ui_text_aligned(jx, jy + 30, 80, 16, TRI_UI_ALIGN_CENTER, 0xffffff, 0.9f, "Jump");
    tri_ui_rect(mx, my, 44, 44, 12, 0x000000, 0.35f);
    tri_ui_text_aligned(mx, my + 12, 44, 18, TRI_UI_ALIGN_CENTER, 0xffffff, 0.9f, "II");
}

static void draw_ui(void) {
    float W = (float)tri_window_inner_width(), H = (float)tri_window_inner_height();
    resumeHovered = false;
    float scale = fminf(1.0f, W / 900.0f);
    if (contentMissing) {
        tri_ui_rect(0, 0, W, H, 0, 0x05080c, 0.9f);
        tri_ui_text(40, 40, 22, 0xffffff, 1, "Afterlight content not found.");
        tri_ui_text(40, 76, 16, 0xdcd6cc, 0.9f, "Run: python3 tools/afterlight/fetch_content.py");
        return;
    }
    if (mode == MODE_TITLE) {
        tri_ui_rect(0, 0, W, H, 0, 0x05080c, 0.25f);
        float tsize = 64 * scale;
        tri_ui_text(48 * scale, H * 0.58f, 15 * scale, 0xffcb79, 0.9f, "TRIDENT  /  AFTERLIGHT CONTENT");
        tri_ui_text(44 * scale, H * 0.58f + 24 * scale, tsize, 0xf4efe6, 1, "Piscine des Ormes");
        tri_ui_text(48 * scale, H * 0.58f + 24 * scale + tri_ui_line_height(tsize), 18 * scale, 0xdcd6cc, 0.85f,
                    "Afterlight's layout, bake and textures, rendered by trident in C.");
        float pulse = 0.55f + 0.45f * sinf((float)titleTime * 3.0f);
        tri_ui_text(48 * scale, H - 64 * scale, 20 * scale, 0xffffff, pulse, touch.active ? "Tap to enter" : "Click to enter");
        if (!touch.active)
            tri_ui_text_aligned(0, H - 60 * scale, W - 40 * scale, 14 * scale, TRI_UI_ALIGN_RIGHT, 0xdcd6cc, 0.7f,
                                "WASD move  /  Shift run  /  Space jump  /  Esc menu");
    } else if (mode == MODE_PLAYING) {
        if (touch.active) draw_touch_ui(W, H);
        else tri_ui_rect(W * 0.5f - 2, H * 0.5f - 2, 4, 4, 2, 0xffffff, 0.7f);
    } else {
        tri_ui_rect(0, 0, W, H, 0, 0x05080c, 0.45f);
        float pw = fminf(360, W - 24), ph = 382, px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
        tri_ui_rect(px, py, pw, ph, 18, 0x11161c, 0.88f);
        tri_ui_text(px + 24, py + 20, 26, 0xf4efe6, 1, "Paused");
        float y = py + 72, rowH = 44, rw = pw - 32;
        if (tri_ui_slider("Sun", &sunStrength, 0, 2, px + 16, y, rw, rowH)) sun->intensity = SUN_INTENSITY * sunStrength;
        y += rowH + 4;
        if (tri_ui_slider("Exposure (EV)", &exposureEV, -2, 2, px + 16, y, rw, rowH)) autoExposure->compensation = exposureEV;
        y += rowH + 20;
        resumeHovered = tri_ui_hovered(px + 16, y, rw, 48);
        if (tri_ui_button("Resume", px + 16, y, rw, 48)) {
            if (touch.active) mode = MODE_PLAYING;
            else enter_playing();
        }
        y += 60;
        if (tri_ui_button("Back to title", px + 16, y, rw, 40)) {
            mode = MODE_TITLE;
            reset_player();
        }
        y += 52;
        if (tri_ui_button("Speed test (25 s, reload to play again)", px + 16, y, rw, 40)) {
            bench = true;   /* the same as ?bench=1 */
            benchStart = -1;
            mode = MODE_PLAYING;
            posed = true;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Events and loop                                                             */
/* -------------------------------------------------------------------------- */

static void on_lock(TriPointerLockControls* c, void* user) {
    (void)c; (void)user;
    if (mode == MODE_TITLE) reset_player();
    mode = MODE_PLAYING;
}

/* Desktop: a click enters the hall right away; pointer lock is asked for but not required.
   Where the browser refuses it (a sandboxed frame, a denied permission), WASD still moves and
   dragging with the left button looks around; Esc opens the menu. */
static bool dragLook;
static float dragX, dragY;
static void enter_playing(void) {
    if (mode == MODE_TITLE) reset_player();
    mode = MODE_PLAYING;
    tri_pointer_lock_controls_lock(controls);
}

static void on_unlock(TriPointerLockControls* c, void* user) {
    (void)c; (void)user;
    if (mode == MODE_PLAYING) mode = MODE_PAUSED;
    keyCount = 0;
}

static void on_event(const TriEvent* e, void* user) {
    (void)user;
    if (touch_event(e)) return;
    switch (e->type) {
    case TRI_EVENT_KEY_DOWN:
        set_key(e->code, true);
        if (e->code && !strcmp(e->code, "Escape") && mode == MODE_PLAYING && !controls->isLocked) {
            mode = MODE_PAUSED;
            keyCount = 0;
        }
        break;
    case TRI_EVENT_KEY_UP: set_key(e->code, false); break;
    case TRI_EVENT_POINTER_DOWN:
        if (e->pointerId > 0) break;   /* touches never ask for pointer lock */
        if (!controls->isLocked && e->button == 0 && (mode == MODE_TITLE || resumeHovered || !tri_ui_wants_pointer())) {
            if (mode == MODE_PAUSED && !resumeHovered) break;   /* clicks on the menu backdrop do nothing */
            enter_playing();
            dragLook = true; dragX = e->clientX; dragY = e->clientY;
        }
        break;
    case TRI_EVENT_POINTER_MOVE:
        if (e->pointerId > 0 || !dragLook) break;
        if (!controls->isLocked && (e->buttons & 1) && mode == MODE_PLAYING) look_by(e->clientX - dragX, e->clientY - dragY);
        dragX = e->clientX; dragY = e->clientY;
        break;
    case TRI_EVENT_POINTER_UP:
        if (e->pointerId == 0) dragLook = false;
        break;
    default: break;
    }
}

static void on_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

#define MAX_PIXEL_RATIO 1.5f
static void post_set_vec2(const char* name, TriVector2 v);
static void post_size(void) {
    int w, h;
    tri_renderer_get_size(renderer, &w, &h);
    /* the scene and effects render at most at 1.5x (phones report 3x); the final pass scales up */
    float pr = fminf(tri_renderer_get_pixel_ratio(renderer), MAX_PIXEL_RATIO);
    int pw = (int)(w * pr), ph = (int)(h * pr);
    if (pw < 1) pw = 1;
    if (ph < 1) ph = 1;
    if (!sceneTarget) {
        TriRenderTargetOptions o = { 0 };
        o.type = TRI_HALF_FLOAT_TYPE;
        o.depthTexture = true;
        sceneTarget = tri_render_target_new(pw, ph, &o);
    } else if (sceneTarget->width != pw || sceneTarget->height != ph) {
        tri_render_target_set_size(sceneTarget, pw, ph);
    }
    tri_shader_material_set_vec2(postMaterial, "resolution", tri_vec2((float)pw, (float)ph));
    int fw = (pw + 1) / 2, fh = (ph + 1) / 2;
    if (!fogTarget) {
        TriRenderTargetOptions o = { 0 };
        o.type = TRI_HALF_FLOAT_TYPE;
        o.noDepthBuffer = true;
        fogTarget = tri_render_target_new(fw, fh, &o);
    } else if (fogTarget->width != fw || fogTarget->height != fh) {
        tri_render_target_set_size(fogTarget, fw, fh);
    }
    post_set_vec2("fogTexel", tri_vec2(1.0f / fw, 1.0f / fh));
    for (int i = 0; i < 2 && useTaa; i++) {
        if (!history[i]) {
            TriRenderTargetOptions o = { 0 };
            o.type = TRI_HALF_FLOAT_TYPE;
            o.noDepthBuffer = true;
            history[i] = tri_render_target_new(pw, ph, &o);
            historyValid = false;
        } else if (history[i]->width != pw || history[i]->height != ph) {
            tri_render_target_set_size(history[i], pw, ph);
            historyValid = false;
        }
    }
    if (taaMaterial) tri_shader_material_set_vec2(taaMaterial, "texel", tri_vec2(1.0f / pw, 1.0f / ph));
}

/* both passes read the same uniforms: set them on each material */
static void post_set_float(const char* name, float v) {
    tri_shader_material_set_float(postMaterial, name, v);
    tri_shader_material_set_float(fogMaterial, name, v);
}
static void post_set_vec3(const char* name, TriVector3 v) {
    tri_shader_material_set_vec3(postMaterial, name, v);
    tri_shader_material_set_vec3(fogMaterial, name, v);
}
static void post_set_vec2(const char* name, TriVector2 v) {
    tri_shader_material_set_vec2(postMaterial, name, v);
    tri_shader_material_set_vec2(fogMaterial, name, v);
}
static void post_set_mat4(const char* name, const TriMatrix4* m) {
    tri_shader_material_set_mat4(postMaterial, name, m);
    tri_shader_material_set_mat4(fogMaterial, name, m);
}

#define AE_REFERENCE (-5.5f)

static void build_post(void) {
    if (useTaa) {
        taaMaterial = tri_shader_material_new(&tri_shader_al_taa);
        taaMaterial->toneMapped = false;
        taaQuad = tri_full_screen_quad_new(taaMaterial);
        tri_shader_material_set_float(taaMaterial, "blend", 0.1f);
    }
    postMaterial = tri_shader_material_new(&tri_shader_al_post);
    postQuad = tri_full_screen_quad_new(postMaterial);
    fogMaterial = tri_shader_material_new(&tri_shader_al_fog);
    fogMaterial->toneMapped = false;
    fogQuad = tri_full_screen_quad_new(fogMaterial);
    post_size();
    TriVector3 dir = tri_vec3_normalize(tri_vec3_sub(sun->position, sun->target->position));
    post_set_vec3("sunDir", dir);
    float k = sunStrength;
    post_set_vec3("sunColor", tri_vec3(15.8f * k, 8.29f * k, 3.48f * k));
    float haze = 0.2f, wb[3] = { 0.80f, 1.0f, 1.32f };
    const char* hz = tri_url_search_param("haze");
    if (hz) haze = (float)atof(hz);
    const char* wbParam = tri_url_search_param("wb");
    if (wbParam) sscanf(wbParam, "%f,%f,%f", &wb[0], &wb[1], &wb[2]);
    post_set_vec3("hazeColor", tri_vec3(0.050f * haze, 0.040f * haze, 0.032f * haze));
    post_set_vec3("whiteBalance", tri_vec3(wb[0], wb[1], wb[2]));
    const char* algaeParam = tri_url_search_param("algae");
    tri_shader_material_set_vec4(postMaterial, "basinMin", tri_vec4(-11.6f, -2.95f, -12.6f, algaeParam ? (float)atof(algaeParam) : 1.0f));
    post_set_vec3("basinMax", tri_vec3(-1.4f, -0.05f, 12.6f));
    /* where Afterlight lays its wet layers: the hall deck, the basin floor */
    const char* wetParam = tri_url_search_param("wet");
    float wetK = wetParam ? (float)atof(wetParam) : 1.0f;
    tri_shader_material_set_vec4(postMaterial, "wetMin0", tri_vec4(-14.5f, -0.25f, -31.5f, 0.75f * wetK));
    post_set_vec3("wetMax0", tri_vec3(5.5f, 0.12f, 17.5f));
    tri_shader_material_set_vec4(postMaterial, "wetMin1", tri_vec4(-11.5f, -2.95f, -12.5f, 0.9f * wetK));
    post_set_vec3("wetMax1", tri_vec3(-1.5f, -0.3f, 12.5f));
    float knob[12] = { 0.0016f, 30.0f, 0.10f, 0.006f, 0.85f, 0.012f, 0.035f, 1.0f, 1.0f, 0.4f, 1.1f, 1.0f };
    const char* names[12] = { "density", "maxDistance", "distortion", "fringe", "vignette", "flare", "grain", "shafts", "reflections",
                              "contrast", "saturation", "frame" };
    for (int i = 0; i < 12; i++) {
        const char* v = tri_url_search_param(names[i]);
        post_set_float(names[i], v ? (float)atof(v) : knob[i]);
    }
    /* ae=reference,strength,maxEV[,debug]: views darker than the reference log2 luminance
       are brightened by strength * the difference (in stops), up to maxEV */
    float ae[4] = { AE_REFERENCE, 0.5f, 1.0f, 0.0f };
    const char* aeParam = tri_url_search_param("ae");
    if (aeParam) sscanf(aeParam, "%f,%f,%f,%f", &ae[0], &ae[1], &ae[2], &ae[3]);
    tri_shader_material_set_vec4(postMaterial, "autoExposure", tri_vec4(ae[0], ae[1], ae[2], ae[3]));
    /* quality=0..1: phones (narrow screens) take fewer shaft, reflection and occlusion samples */
    float quality = tri_window_inner_width() < 900 ? 0.5f : 1.0f;
    const char* qParam = tri_url_search_param("quality");
    if (qParam) quality = (float)atof(qParam);
    post_set_float("quality", quality);
    /* ao=radius,strength: screen-space ambient occlusion */
    float ao[2] = { 0.45f, 0.8f };
    const char* aoParam = tri_url_search_param("ao");
    if (aoParam) sscanf(aoParam, "%f,%f", &ao[0], &ao[1]);
    tri_shader_material_set_vec2(fogMaterial, "aoParams", tri_vec2(ao[0], ao[1]));
    /* Afterlight's baked reflection probes, for reflections that leave the screen */
    TriTexture* spec = tri_texture_loader_load("afterlight/light/specular.webp");
    if (spec) {
        spec->colorSpace = TRI_NO_COLOR_SPACE;   /* decoded in the shader */
        spec->generateMipmaps = false;
        spec->minFilter = spec->magFilter = TRI_LINEAR_FILTER;
        spec->needsUpdate = true;
        tri_shader_material_set_texture(postMaterial, "tSpecular", spec);
    }
    /* the probe centers, from the page export (spec_centers.json) */
    static const float centers[20][3] = {
        { -6.5f, -0.51f, -9 }, { -6.5f, -0.51f, -3 }, { -6.5f, -0.51f, 3 }, { -6.5f, -0.51f, 9 },
        { -5.1f, 2.14f, -12 }, { -5.1f, 2.14f, -4 }, { -5.1f, 2.14f, 4 }, { -5.1f, 2.14f, 12 },
        { 2.28f, 5.97f, -0.6f }, { 7.6f, 1.66f, -7 }, { 7.6f, 1.66f, 0 }, { 7.6f, 1.66f, 7 },
        { -6.45f, 1.62f, -21.24f }, { -6.49f, 1.62f, -28.27f }, { -10.84f, 1.7f, -20.56f }, { -10.84f, 1.7f, -28.54f },
        { 0.36f, 1.64f, -21.28f }, { 0.1f, 1.67f, -29.17f }, { -17.2f, 2.32f, -1.69f }, { 12.15f, 2.38f, 0.22f } };
    float cdata[20 * 4];
    for (int i = 0; i < 20; i++) { cdata[i * 4] = centers[i][0]; cdata[i * 4 + 1] = centers[i][1]; cdata[i * 4 + 2] = centers[i][2]; cdata[i * 4 + 3] = 1; }
    TriTexture* ct = tri_data_texture_new(cdata, 20, 1, TRI_RGBA_FORMAT, TRI_FLOAT_TYPE);
    ct->needsUpdate = true;
    tri_shader_material_set_texture(postMaterial, "tProbeCenters", ct);
    /* the bake's units: radiance = 8 rgb^2 (the same scale as the probe grid's irradiance / pi) */
    post_set_vec3("specScale", tri_vec3(8.0f * giScale * giTint[0], 8.0f * giScale * giTint[1], 8.0f * giScale * giTint[2]));
    eye = tri_auto_exposure_pass_new();
    eye->centerWeight = 0.6f;
    eye->speedUp = 1.5f;
    eye->speedDown = 0.8f;
}

/* scene -> HDR target with depth, then one full-screen pass to the canvas */
static void render_post(float delta) {
    postTime += delta;
    post_size();
    TriCamera* cam = (TriCamera*)camera;
    TriMatrix4 projection = cam->projectionMatrix, projectionInverse = cam->projectionMatrixInverse;
    if (useTaa) {
        /* a sub-pixel shift of the whole image, a different one each frame (Halton 2, 3) */
        taaFrame++;
        float jx = 0, jy = 0, f = 0.5f;
        for (unsigned i = (taaFrame % 16) + 1; i; i /= 2, f *= 0.5f) jx += f * (float)(i % 2);
        f = 1.0f / 3.0f;
        for (unsigned i = (taaFrame % 16) + 1; i; i /= 3, f /= 3.0f) jy += f * (float)(i % 3);
        cam->projectionMatrix.elements[8] += (jx - 0.5f) * 2.0f / (float)sceneTarget->width;
        cam->projectionMatrix.elements[9] += (jy - 0.5f) * 2.0f / (float)sceneTarget->height;
        cam->projectionMatrixInverse = tri_mat4_invert(&cam->projectionMatrix);
    }
    tri_renderer_set_render_target(renderer, sceneTarget);
    tri_renderer_render(renderer, scene, camera);
    tri_renderer_set_render_target(renderer, NULL);
    cam->projectionMatrix = projection;
    cam->projectionMatrixInverse = projectionInverse;
    TriTexture* sceneColor = sceneTarget->texture;
    if (useTaa) {
        TriRenderTarget* out = history[historyIndex];
        TriRenderTarget* prev = history[1 - historyIndex];
        TriMatrix4 vpNow = tri_mat4_multiply(&cam->projectionMatrix, &cam->matrixWorldInverse);
        tri_shader_material_set_texture(taaMaterial, "tCurrent", sceneTarget->texture);
        tri_shader_material_set_texture(taaMaterial, "tHistory", prev->texture);
        tri_shader_material_set_texture(taaMaterial, "tDepthT", sceneTarget->depthTexture);
        tri_shader_material_set_mat4(taaMaterial, "projInverseT", &cam->projectionMatrixInverse);
        tri_shader_material_set_mat4(taaMaterial, "camWorldT", &cam->matrixWorld);
        tri_shader_material_set_mat4(taaMaterial, "prevViewProj", historyValid ? &prevViewProj : &vpNow);
        tri_shader_material_set_float(taaMaterial, "blend", historyValid ? 0.1f : 1.0f);
        tri_renderer_set_render_target(renderer, out);
        tri_full_screen_quad_render(taaQuad, renderer);
        tri_renderer_set_render_target(renderer, NULL);
        prevViewProj = vpNow;
        historyValid = true;
        historyIndex = 1 - historyIndex;
        sceneColor = out->texture;
    }

    tri_shader_material_set_texture(postMaterial, "tScene", sceneColor);
    tri_shader_material_set_texture(postMaterial, "tDepth", sceneTarget->depthTexture);
    if (sun->shadow->map) tri_shader_material_set_texture(postMaterial, "tShadow", sun->shadow->map->depthTexture);
    post_set_mat4("shadowMatrix", &sun->shadow->matrix);
    post_set_mat4("projInverse", &cam->projectionMatrixInverse);
    post_set_mat4("camWorld", &cam->matrixWorld);
    post_set_vec3("camPos", camera->position);
    TriMatrix4 vp = tri_mat4_multiply(&cam->projectionMatrix, &cam->matrixWorldInverse);
    post_set_mat4("viewProj", &vp);
    post_set_vec2("nearFar", tri_vec2(camera->near, camera->far));
    post_set_float("time", postTime);

    /* where the sun is on screen */
    TriVector3 dir = tri_vec3_normalize(tri_vec3_sub(sun->position, sun->target->position));
    TriVector3 far = tri_vec3_add(camera->position, tri_vec3_multiply_scalar(dir, 100.0f));
    TriVector3 v = tri_vec3_apply_matrix4(far, &cam->matrixWorldInverse);
    TriVector4 ss = tri_vec4(0, 0, 0, 0);
    if (v.z < 0) {
        TriVector3 ndc = tri_vec3_apply_matrix4(v, &cam->projectionMatrix);
        ss = tri_vec4(ndc.x * 0.5f + 0.5f, ndc.y * 0.5f + 0.5f, 1, 0);
    }
    tri_shader_material_set_vec4(postMaterial, "sunScreen", ss);

    tri_shader_material_set_texture(fogMaterial, "tDepth", sceneTarget->depthTexture);
    if (sun->shadow->map) tri_shader_material_set_texture(fogMaterial, "tShadow", sun->shadow->map->depthTexture);
    tri_renderer_set_render_target(renderer, fogTarget);
    tri_full_screen_quad_render(fogQuad, renderer);
    tri_renderer_set_render_target(renderer, NULL);
    tri_shader_material_set_texture(postMaterial, "tFog", fogTarget->texture);
    tri_shader_material_set_texture(postMaterial, "tAdapted", tri_auto_exposure_pass_meter(eye, renderer, sceneColor, delta));
    tri_full_screen_quad_render(postQuad, renderer);
}

static void bench_pose(double seconds) {
    double w = 2.0 * PI * fmod(seconds / BENCH_LENGTH, 1.0);
    camera->position = tri_vec3((float)(-4.5 + 1.5 * sin(w)), 1.6f, (float)(15.0 - 25.0 * (0.5 - 0.5 * cos(w))));
    camera->rotation = tri_euler(-0.05f, (float)(0.4 * sin(w)), 0, TRI_EULER_YXZ);
}

static int cmp_float(const void* a, const void* b) { float x = *(const float*)a, y = *(const float*)b; return (x > y) - (x < y); }

static void bench_frame(double time) {
    if (benchStart < 0) { benchStart = benchLast = time; }
    double t = (time - benchStart) / 1000.0;
    bench_pose(t);
    if (t > BENCH_WARMUP && t < BENCH_WARMUP + BENCH_LENGTH && benchCount < 4096) benchFrames[benchCount++] = (float)(time - benchLast);
    benchLast = time;
    if (t >= BENCH_WARMUP + BENCH_LENGTH && !benchResult[0] && benchCount > 0) {
        qsort(benchFrames, (size_t)benchCount, sizeof(float), cmp_float);
        float median = benchFrames[benchCount / 2], p90 = benchFrames[benchCount * 9 / 10];
        int w, h;
        tri_renderer_get_size(renderer, &w, &h);
        snprintf(benchResult, sizeof(benchResult), "trident: median %.1f ms (%.0f fps), p90 %.1f ms, %d frames, render %dx%d",
                 median, 1000.0f / median, p90, benchCount, sceneTarget ? sceneTarget->width : w, sceneTarget ? sceneTarget->height : h);
        printf("%s\n", benchResult);
    }
}

static void draw_bench(void) {
    char line[96];
    if (benchResult[0]) snprintf(line, sizeof(line), "%s", "bench done");
    else {
        double t = (benchLast - benchStart) / 1000.0;
        snprintf(line, sizeof(line), t < BENCH_WARMUP ? "bench: warming up" : "bench: measuring, %.0f s left", BENCH_WARMUP + BENCH_LENGTH - t);
    }
    float W = (float)tri_window_inner_width();
    const char* text = benchResult[0] ? benchResult : line;
    float size = fminf(16.0f, W / 32.0f);
    tri_ui_rect(8, 8, tri_ui_text_width(size, text) + 20, size * 1.6f + 12, 8, 0x000000, 0.65f);
    tri_ui_text(18, 14, size, 0xffffff, 1, text);
}

/* -------------------------------------------------------------------------- */
/* Frame-time readout (top right): frame interval, GPU time and CPU time        */
/* -------------------------------------------------------------------------- */
/* The frame interval is capped by the display (16.7 ms at 60 Hz); the GPU time is what one
   frame actually costs, measured with WebGL's EXT_disjoint_timer_query_webgl2 where the browser
   offers it (desktop Chrome / Edge; not Safari). CPU time is this function's own work. */
#ifdef __EMSCRIPTEN__
EM_JS(void, al_gpu_begin, (void), {
    var gl = GL.currentContext && GL.currentContext.GLctx;
    if (!gl) return;
    var s = Module.alGpu;
    if (!s) s = Module.alGpu = { ext: gl.getExtension('EXT_disjoint_timer_query_webgl2'), pending: [], ms: -1, active: null };
    if (!s.ext || s.active || s.pending.length > 4) return;
    s.active = gl.createQuery();
    gl.beginQuery(s.ext.TIME_ELAPSED_EXT, s.active);
});
EM_JS(double, al_gpu_end, (void), {
    var gl = GL.currentContext && GL.currentContext.GLctx, s = Module.alGpu;
    if (!gl || !s || !s.ext) return -1;
    if (s.active) { gl.endQuery(s.ext.TIME_ELAPSED_EXT); s.pending.push(s.active); s.active = null; }
    while (s.pending.length && gl.getQueryParameter(s.pending[0], gl.QUERY_RESULT_AVAILABLE)) {
        var q = s.pending.shift();
        if (!gl.getParameter(s.ext.GPU_DISJOINT_EXT)) s.ms = gl.getQueryParameter(q, gl.QUERY_RESULT) / 1e6;
        gl.deleteQuery(q);
    }
    return s.ms;
});
static double al_now_ms(void) { return emscripten_get_now(); }
#else
static void al_gpu_begin(void) {}
static double al_gpu_end(void) { return -1; }
static double al_now_ms(void) { return 0; }   /* native: frame interval only */
#endif

static struct { double sumFrame, sumGpu, sumCpu; int n, nGpu; double shownAt; int calls, triangles; char text[128], text2[64]; } perf;

static void perf_add(double frameMs, double gpuMs, double cpuMs, double time) {
    perf.sumFrame += frameMs; perf.sumCpu += cpuMs; perf.n++;
    if (gpuMs >= 0) { perf.sumGpu += gpuMs; perf.nGpu++; }
    if (time - perf.shownAt < 500 || perf.n == 0) return;
    double f = perf.sumFrame / perf.n, c = perf.sumCpu / perf.n;
    char gpu[32] = "no GPU timer here";
    if (perf.nGpu) snprintf(gpu, sizeof(gpu), "GPU %.1f ms", perf.sumGpu / perf.nGpu);
    snprintf(perf.text, sizeof(perf.text), "%s   frame %.1f ms (%.0f fps)   CPU %.1f ms", gpu, f, 1000.0 / f, c);
    snprintf(perf.text2, sizeof(perf.text2), "%d draws, %.2fM triangles", perf.calls, perf.triangles / 1e6);
    if (bench && !benchResult[0]) printf("perf: %s | %s\n", perf.text, perf.text2);
    perf.sumFrame = perf.sumGpu = perf.sumCpu = 0; perf.n = perf.nGpu = 0;
    perf.shownAt = time;
}

static void draw_perf(void) {
    if (!perf.text[0]) return;
    float W = (float)tri_window_inner_width();
    float size = fminf(14.0f, W / 40.0f), lh = size * 1.45f;
    float tw = fmaxf(tri_ui_text_width(size, perf.text), tri_ui_text_width(size, perf.text2));
    tri_ui_rect(W - tw - 40, 8, tw + 32, lh * 2 + 12, 8, 0x000000, 0.55f);
    tri_ui_text_aligned(0, 14, W - 24, size, TRI_UI_ALIGN_RIGHT, 0xffffff, 0.9f, perf.text);
    tri_ui_text_aligned(0, 14 + lh, W - 24, size, TRI_UI_ALIGN_RIGHT, 0xffffff, 0.75f, perf.text2);
}

static void animate(double time, void* user) {
    (void)user;
    static double lastTime = -1;
    double cpuStart = al_now_ms();
    al_gpu_begin();
    if (bench) bench_frame(time);
    tri_timer_update(&timer, time);
    float delta = fminf(0.05f, tri_timer_get_delta(&timer));
    titleTime += delta;
    if (mode == MODE_TITLE) {
        title_camera(titleTime);
    } else if (mode == MODE_PLAYING && !posed) {
        float dt = delta / STEPS_PER_FRAME;
        for (int i = 0; i < STEPS_PER_FRAME; i++) {
            player_controls(dt);
            update_player(dt);
        }
        if (camera->position.y < -10) reset_player();
    }
    if (usePost) render_post(delta);
    else tri_renderer_render(renderer, scene, camera);
    if (showUi && !bench) draw_ui();
    if (bench) draw_bench();
    if (showUi) draw_perf();
    static int framesDrawn = 0;
    if (++framesDrawn % 60 == 3)   /* textures first seen later are uploaded later */
    {
        for (int i = 0; i < textureCount; i++) release_uploaded_texture(textureCache[i].texture);
        if (probeGrid) release_uploaded_texture(probeGrid->texture);
    }
    double gpuMs = al_gpu_end();
    TriRenderInfo ri = tri_renderer_info(renderer);
    perf.calls = ri.calls; perf.triangles = ri.triangles;
    if (lastTime >= 0) perf_add(time - lastTime, gpuMs, al_now_ms() - cpuStart, time);
    lastTime = time;
}

int main(void) {
    const char* uiParam = tri_url_search_param("ui");
    showUi = !(uiParam && strcmp(uiParam, "0") == 0);

    const char* postParam = tri_url_search_param("post");   /* post=0: the renderer's own HDR output and effects */
    usePost = !(postParam && strcmp(postParam, "0") == 0);
    const char* taaParam = tri_url_search_param("taa");
    if (taaParam && atoi(taaParam) == 0) useTaa = false;
    /* with the post pass the canvas only receives a full-screen quad: TAA smooths the edges */
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = !(usePost && useTaa),
                                                         .outputBufferType = usePost ? TRI_UNSIGNED_BYTE_TYPE : TRI_HALF_FLOAT_TYPE });
    /* phones: cap the pixel ratio, the scene is fill-rate heavy */
    tri_renderer_set_pixel_ratio(renderer, fminf(tri_window_device_pixel_ratio(), MAX_PIXEL_RATIO));
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: afterlight");
    renderer->shadowMap.enabled = true;
    renderer->shadowMap.type = TRI_PCSS_SHADOW_MAP;
    renderer->toneMapping = TRI_ACES_FILMIC_TONE_MAPPING;
    const char* tmParam = tri_url_search_param("tm");
    if (tmParam && strcmp(tmParam, "agx") == 0) renderer->toneMapping = TRI_AGX_TONE_MAPPING;

    scene = tri_scene_new();
    scene->background = tri_color_rgb(2.2f, 1.6f, 1.1f);   /* warm evening sky, HDR */
    scene->hasBackground = true;

    camera = tri_perspective_camera_new(74, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.05f, 200);
    camera->rotation.order = TRI_EULER_YXZ;

    level = tri_group_new();
    tri_object3d_add(scene, level);
    const char* giParam = tri_url_search_param("gi");
    if (giParam) giScale = (float)atof(giParam);
    const char* gtParam = tri_url_search_param("gt");
    if (gtParam) sscanf(gtParam, "%f,%f,%f", &giTint[0], &giTint[1], &giTint[2]);
    colorParam = tri_url_search_param("color");
    if (tri_window_inner_width() < 900) textureMaxSize = 512;
    const char* texParam = tri_url_search_param("texmax");
    if (texParam) textureMaxSize = atoi(texParam);
    const char* roofParam = tri_url_search_param("roof");
    if (roofParam) roofShade = (float)atof(roofParam);
    const char* vcParam = tri_url_search_param("vc");
    if (vcParam) useVertexColors = atoi(vcParam) != 0;
    const char* pgParam = tri_url_search_param("pgrid");   /* pgrid=0: per-vertex GI only */
    if (pgParam) usePerPixelGI = atoi(pgParam) != 0;
    bool loaded = load_probes();
    if (loaded) estimate_outside();
    if (loaded && usePerPixelGI) {
        build_probe_grid();
        tri_object3d_add(scene, probeGrid);
    }
    if (!(loaded && load_scene())) {
        contentMissing = true;
        fprintf(stderr, "afterlight: content missing, see tools/afterlight/\n");
    }
    /* the meshes carry their light now; the decoded probes are only needed while building them */
    free(probes); probes = NULL;
    build_lights();
    const char* sunParam = tri_url_search_param("sun");
    if (sunParam) { sunStrength = (float)atof(sunParam); sun->intensity = SUN_INTENSITY * sunStrength; }

    autoExposure = tri_auto_exposure_pass_new();
    autoExposure->key = 0.14f;
    bloom = tri_unreal_bloom_pass_new(tri_vec2((float)tri_window_inner_width(), (float)tri_window_inner_height()), 0.08f, 0.3f, 2.5f);
    void* effects[2] = { autoExposure, bloom };
    const char* fx = tri_url_search_param("fx");   /* fx=0: no effects, fx=1: exposure only */
    /* Afterlight keeps a fixed exposure; auto exposure (fx=1) is there for testing */
    if (!usePost) tri_renderer_set_effects(renderer, effects, fx ? atoi(fx) : 0);
    else build_post();
    renderer->toneMappingExposure = usePost ? 2.7f : 4.0f;
    const char* expParam = tri_url_search_param("exp");
    if (expParam) renderer->toneMappingExposure = (float)atof(expParam);
    const char* keyParam = tri_url_search_param("key");
    if (keyParam) autoExposure->key = (float)atof(keyParam);

    if (!contentMissing) build_collision();
    else worldOctree = tri_octree_new();

    controls = tri_pointer_lock_controls_new(camera);
    controls->onLock = on_lock;
    controls->onUnlock = on_unlock;
    reset_player();
    const char* poseParam = tri_url_search_param("pose");
    if (poseParam) {
        float v[5] = { 0 };
        sscanf(poseParam, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
        player = tri_capsule(tri_vec3(v[0], v[1] - 1.25f, v[2]), tri_vec3(v[0], v[1], v[2]), 0.35f);
        camera->position = player.end;
        camera->rotation = tri_euler(v[4], v[3], 0, TRI_EULER_YXZ);
        mode = MODE_PLAYING;
        posed = true;
    }

    const char* benchParam = tri_url_search_param("bench");
    if (benchParam && atoi(benchParam) == 1) { bench = true; mode = MODE_PLAYING; posed = true; }

    timer = tri_timer();
    tri_window_add_event_listener(on_event, NULL);
    tri_window_add_resize_listener(on_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
