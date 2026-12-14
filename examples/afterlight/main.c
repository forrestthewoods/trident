/*
    afterlight -- the Piscine des Ormes pool hall, built from Afterlight's own content.

    Afterlight is a web demo whose author lets anyone reuse its content. This example uses
    that content only (layout, baked light, textures); all code here is trident's own:
      - light/charts.json lists every lit surface of the hall as a planar chart (an origin and
        two edge vectors) with a rectangle in the baked light atlas. Each chart becomes a quad,
        with uv1 pointing into the atlas.
      - light/irradiance.webp is the atlas: two 8-bit layers stacked vertically (sky light and
        bounced light), each storing the square root of its irradiance. They are combined once
        at load into a light map that the standard MeshStandardMaterial.lightMap path reads.
      - surface/<name>.webp are the material textures (color and "-n" normal maps).
    Fetch the content first:  python3 tools/afterlight/fetch_content.py

    On top: a low PCSS sun through the west windows (cached shadow map), HDR output with auto
    exposure and bloom, capsule-vs-octree walking. Desktop: click, WASD, mouse, Space, Esc.
    Phones and tablets: left thumb moves, right thumb looks, buttons jump and open the menu.
    ?ui=0 hides the overlay.
*/
#include "trident.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846f
#define GRAVITY 30.0f
#define STEPS_PER_FRAME 5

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

static Mode mode = MODE_TITLE;
static bool showUi = true;
static TriCapsule player;
static TriVector3 playerVelocity;
static bool playerOnFloor;
static double titleTime;
static float exposureEV = 0;
static float sunStrength = 0.35f;
static bool resumeHovered;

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
/* Content: charts, baked light, textures                                      */
/* -------------------------------------------------------------------------- */

typedef struct Chart {
    float o[3], u[3], v[3];
    int   rect[4];
} Chart;

static Chart* charts;
static int chartCount, atlasW, atlasH;

static bool load_charts(void) {
    size_t size = 0;
    unsigned char* data = (unsigned char*)tri_file_loader_load("afterlight/charts.bin", &size);
    if (!data || size < 12) return false;
    int header[3];
    memcpy(header, data, sizeof(header));
    chartCount = header[0]; atlasW = header[1]; atlasH = header[2];
    if (size != 12 + (size_t)chartCount * sizeof(Chart)) { tri_file_free(data); return false; }
    charts = (Chart*)malloc(sizeof(Chart) * chartCount);
    memcpy(charts, data + 12, sizeof(Chart) * chartCount);
    tri_file_free(data);
    return true;
}

static float srgb_encode(float x) {
    x = fminf(fmaxf(x, 0.0f), 1.0f);
    return x <= 0.0031308f ? x * 12.92f : 1.055f * powf(x, 1.0f / 2.4f) - 0.055f;
}

/* The atlas stores sqrt(irradiance) per layer: sky on top, bounce below. The sum of both
   layers' squares (max 2 per channel) is stored as an sRGB-encoded 8-bit light map of
   irradiance / 2, so the GPU's sRGB decode gives back linear values; lightMapIntensity
   restores the scale. */
#define LIGHTMAP_SCALE 2.0f

static TriTexture* load_light_map(void) {
    TriTexture* atlas = tri_texture_loader_load("afterlight/light/irradiance.webp");
    if (!atlas) return NULL;
    int w = atlas->image.width, h = atlas->image.height / 2;
    const uint8_t* src = (const uint8_t*)atlas->image.data;
    uint8_t* px = (uint8_t*)malloc((size_t)w * h * 4);
    uint8_t lut[256 * 2 + 1];
    /* table: (a^2 + b^2) as an integer sum of squares 0..2*255^2, quantized to 513 steps */
    for (int i = 0; i <= 512; i++) lut[i] = (uint8_t)(srgb_encode(i / 512.0f) * 255.0f + 0.5f);
    for (int y = 0; y < h; y++) {
        const uint8_t* top = src + (size_t)y * w * 4;
        const uint8_t* bottom = src + (size_t)(y + h) * w * 4;
        uint8_t* out = px + (size_t)y * w * 4;
        for (int x = 0; x < w; x++) {
            for (int c = 0; c < 3; c++) {
                float a = top[x * 4 + c] / 255.0f, b = bottom[x * 4 + c] / 255.0f;
                float l = (a * a + b * b) / LIGHTMAP_SCALE;          /* 0..1 */
                out[x * 4 + c] = lut[(int)(l * 512.0f + 0.5f)];
            }
            out[x * 4 + 3] = 255;
        }
    }
    tri_texture_dispose(atlas);
    TriTexture* t = tri_data_texture_new(px, w, h, TRI_RGBA_FORMAT, TRI_UNSIGNED_BYTE_TYPE);
    free(px);
    t->colorSpace = TRI_SRGB_COLOR_SPACE;
    t->channel = 1;
    t->magFilter = TRI_LINEAR_FILTER;
    t->minFilter = TRI_LINEAR_FILTER;
    t->needsUpdate = true;
    return t;
}

typedef struct Surface {
    const char*  name;        /* surface/<name>.webp and surface/<name>-n.webp */
    float        meters;      /* size of one texture repeat */
    float        roughness;
    float        normalScale;
    TriMeshStandardMaterial* material;
    /* geometry being collected */
    float* position; float* normal; float* uv; float* uv1;
    int count, cap;
} Surface;

enum { S_TILE, S_POOL, S_PLASTER, S_PAINT, S_CEILING, S_FLOOR, S_CONCRETE, S_DAMAGED, S_IRON, S_COUNT };
static Surface surfaces[S_COUNT] = {
    [S_TILE]     = { "tile", 0.9f, 0.45f, 0.8f },
    [S_POOL]     = { "lagoon", 2.0f, 0.35f, 0.6f },
    [S_PLASTER]  = { "plaster", 2.5f, 0.9f, 1.0f },
    [S_PAINT]    = { "paint", 2.2f, 0.8f, 1.0f },
    [S_CEILING]  = { "ceiling", 3.0f, 0.95f, 1.0f },
    [S_FLOOR]    = { "floor", 2.0f, 0.75f, 1.0f },
    [S_CONCRETE] = { "concrete", 2.5f, 0.85f, 1.0f },
    [S_DAMAGED]  = { "damaged", 2.5f, 0.9f, 1.0f },
    [S_IRON]     = { "iron", 1.0f, 0.55f, 1.0f },
};

static TriTexture* load_surface_texture(const char* name, bool normal) {
    char path[128];
    snprintf(path, sizeof(path), "afterlight/surface/%s%s.webp", name, normal ? "-n" : "");
    TriTexture* t = tri_texture_loader_load(path);
    if (!t) return NULL;
    t->wrapS = t->wrapT = TRI_REPEAT_WRAPPING;
    t->colorSpace = normal ? TRI_NO_COLOR_SPACE : TRI_SRGB_COLOR_SPACE;
    t->anisotropy = 8;
    return t;
}

/* Which material a chart gets: from its height, facing and size. */
static int classify(const Chart* c, const float n[3]) {
    float y0 = fminf(c->o[1], fminf(c->o[1] + c->u[1], fminf(c->o[1] + c->v[1], c->o[1] + c->u[1] + c->v[1])));
    float y1 = fmaxf(c->o[1], fmaxf(c->o[1] + c->u[1], fmaxf(c->o[1] + c->v[1], c->o[1] + c->u[1] + c->v[1])));
    float cx = c->o[0] + 0.5f * (c->u[0] + c->v[0]);
    float lu = sqrtf(c->u[0] * c->u[0] + c->u[1] * c->u[1] + c->u[2] * c->u[2]);
    float lv = sqrtf(c->v[0] * c->v[0] + c->v[1] * c->v[1] + c->v[2] * c->v[2]);
    bool hall = cx < 5.6f && c->o[2] > -18.0f && c->o[2] < 18.0f;
    if (y1 < -0.05f) return S_POOL;                       /* below the deck: the basin */
    if (n[1] > 0.7f) {
        if (y0 < 0.45f) return hall ? S_TILE : S_FLOOR;   /* deck and room floors */
        return S_CONCRETE;                                /* balconies, ledges, sills */
    }
    if (n[1] < -0.7f) return y0 > 6.0f ? S_CEILING : S_CONCRETE;
    if (fminf(lu, lv) < 0.35f) return S_IRON;             /* thin strips: frames, rails */
    if (y1 < 1.6f && hall) return S_TILE;                 /* tiled dado */
    if (!hall) return cx > 5.6f ? S_DAMAGED : S_PAINT;
    return S_PLASTER;
}

static void push_vertex(Surface* s, const float p[3], const float n[3], float u, float v, float u1, float v1) {
    if (s->count == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 1024;
        s->position = (float*)realloc(s->position, sizeof(float) * 3 * s->cap);
        s->normal = (float*)realloc(s->normal, sizeof(float) * 3 * s->cap);
        s->uv = (float*)realloc(s->uv, sizeof(float) * 2 * s->cap);
        s->uv1 = (float*)realloc(s->uv1, sizeof(float) * 2 * s->cap);
    }
    memcpy(s->position + s->count * 3, p, sizeof(float) * 3);
    memcpy(s->normal + s->count * 3, n, sizeof(float) * 3);
    s->uv[s->count * 2] = u; s->uv[s->count * 2 + 1] = v;
    s->uv1[s->count * 2] = u1; s->uv1[s->count * 2 + 1] = v1;
    s->count++;
}

/* Planar texture coordinates in meters, by the chart's dominant axis, so neighbouring charts
   continue each other's pattern. */
static void planar_uv(const float p[3], const float n[3], float meters, float* u, float* v) {
    float ax = fabsf(n[0]), ay = fabsf(n[1]), az = fabsf(n[2]);
    if (ay >= ax && ay >= az) { *u = p[0]; *v = -p[2]; }
    else if (ax >= az)        { *u = n[0] > 0 ? -p[2] : p[2]; *v = p[1]; }
    else                      { *u = n[2] > 0 ? p[0] : -p[0]; *v = p[1]; }
    *u /= meters; *v /= meters;
}

/* Distance along a ray to the nearest other chart, or -1. */
static float ray_charts(const float p[3], const float d[3], int skip) {
    float best = -1;
    for (int i = 0; i < chartCount; i++) {
        if (i == skip) continue;
        const Chart* c = &charts[i];
        float n[3] = { c->u[1] * c->v[2] - c->u[2] * c->v[1], c->u[2] * c->v[0] - c->u[0] * c->v[2], c->u[0] * c->v[1] - c->u[1] * c->v[0] };
        float denom = n[0] * d[0] + n[1] * d[1] + n[2] * d[2];
        if (fabsf(denom) < 1e-9f) continue;
        float w[3] = { c->o[0] - p[0], c->o[1] - p[1], c->o[2] - p[2] };
        float t = (n[0] * w[0] + n[1] * w[1] + n[2] * w[2]) / denom;
        if (t <= 1e-3f || (best >= 0 && t >= best)) continue;
        /* hit point in chart coordinates: solve q = s u + t v (least squares on the plane) */
        float q[3] = { p[0] + d[0] * t - c->o[0], p[1] + d[1] * t - c->o[1], p[2] + d[2] * t - c->o[2] };
        float uu = c->u[0] * c->u[0] + c->u[1] * c->u[1] + c->u[2] * c->u[2];
        float vv = c->v[0] * c->v[0] + c->v[1] * c->v[1] + c->v[2] * c->v[2];
        float uv = c->u[0] * c->v[0] + c->u[1] * c->v[1] + c->u[2] * c->v[2];
        float qu = q[0] * c->u[0] + q[1] * c->u[1] + q[2] * c->u[2];
        float qv = q[0] * c->v[0] + q[1] * c->v[1] + q[2] * c->v[2];
        float det = uu * vv - uv * uv;
        if (fabsf(det) < 1e-12f) continue;
        float a = (qu * vv - qv * uv) / det, b = (qv * uu - qu * uv) / det;
        if (a < 0 || a > 1 || b < 0 || b > 1) continue;
        best = t;
    }
    return best;
}

/* The charts' winding does not say which side faces the room. Make each chart face the side
   with more free space in front of it; a side that sees nothing at all is outside the
   building (or the ground), so it counts as nearly closed. Probed at three points per chart. */
static bool faces_reversed(int index, const float n[3]) {
    const Chart* c = &charts[index];
    const float probes[3][2] = { { 0.5f, 0.5f }, { 0.25f, 0.3f }, { 0.7f, 0.75f } };
    float front = 0, back = 0;
    for (int k = 0; k < 3; k++) {
        float p[3], nd[3] = { -n[0], -n[1], -n[2] };
        for (int a = 0; a < 3; a++) p[a] = c->o[a] + probes[k][0] * c->u[a] + probes[k][1] * c->v[a];
        float f = ray_charts(p, n, index), b = ray_charts(p, nd, index);
        front += f < 0 ? 0.5f : fminf(f, 30.0f);
        back += b < 0 ? 0.5f : fminf(b, 30.0f);
    }
    return back > front;
}

static void build_level(TriTexture* lightMap) {
    for (int i = 0; i < chartCount; i++) {
        const Chart* c = &charts[i];
        float n[3] = { c->u[1] * c->v[2] - c->u[2] * c->v[1], c->u[2] * c->v[0] - c->u[0] * c->v[2], c->u[0] * c->v[1] - c->u[1] * c->v[0] };
        float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len < 1e-8f) continue;
        n[0] /= len; n[1] /= len; n[2] /= len;
        bool reversed = faces_reversed(i, n);
        if (reversed) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
        Surface* s = &surfaces[classify(c, n)];
        /* corners (s, t) in chart space; the atlas rect maps s to x and t to y */
        const float st[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        float P[4][3], UV[4][2], UV1[4][2];
        for (int k = 0; k < 4; k++) {
            for (int a = 0; a < 3; a++) P[k][a] = c->o[a] + st[k][0] * c->u[a] + st[k][1] * c->v[a];
            planar_uv(P[k], n, s->meters, &UV[k][0], &UV[k][1]);
            UV1[k][0] = (c->rect[0] + st[k][0] * c->rect[2]) / (float)atlasW;
            UV1[k][1] = (c->rect[1] + st[k][1] * c->rect[3]) / (float)atlasH;
        }
        static const int front[6] = { 0, 1, 2, 0, 2, 3 }, back[6] = { 0, 2, 1, 0, 3, 2 };
        const int* tri = reversed ? back : front;
        for (int k = 0; k < 6; k++) push_vertex(s, P[tri[k]], n, UV[tri[k]][0], UV[tri[k]][1], UV1[tri[k]][0], UV1[tri[k]][1]);
    }
    for (int i = 0; i < S_COUNT; i++) {
        Surface* s = &surfaces[i];
        if (!s->count) continue;
        TriMeshStandardMaterial* m = tri_mesh_standard_material_new();
        m->map = load_surface_texture(s->name, false);
        m->normalMap = load_surface_texture(s->name, true);
        m->normalScale = tri_vec2(s->normalScale, s->normalScale);
        m->roughness = s->roughness;
        m->lightMap = lightMap;
        /* the atlas is stored about 3x darker than our sun's scale; 3 matches the sunlit patches */
        m->lightMapIntensity = LIGHTMAP_SCALE * PI * 3.0f;
        m->side = TRI_DOUBLE_SIDE;
        if (i == S_IRON) m->metalness = 0.3f;
        s->material = m;
        TriBufferGeometry* g = tri_buffer_geometry_new();
        tri_buffer_geometry_set_attribute(g, "position", tri_buffer_attribute_new(s->position, s->count, 3));
        tri_buffer_geometry_set_attribute(g, "normal", tri_buffer_attribute_new(s->normal, s->count, 3));
        tri_buffer_geometry_set_attribute(g, "uv", tri_buffer_attribute_new(s->uv, s->count, 2));
        tri_buffer_geometry_set_attribute(g, "uv1", tri_buffer_attribute_new(s->uv1, s->count, 2));
        TriMesh* mesh = tri_mesh_new(g, m);
        mesh->castShadow = true;
        mesh->receiveShadow = true;
        tri_object3d_add(level, mesh);
        free(s->position); free(s->normal); free(s->uv); free(s->uv1);
    }
}

/* The water: a clear sheet over the basin. */
static void build_water(void) {
    TriMeshStandardMaterial* water = tri_mesh_standard_material_new();
    water->color = tri_color_hex(0x1f5a63);
    water->roughness = 0.05f;
    water->metalness = 0.0f;
    water->transparent = true;
    water->opacity = 0.62f;
    water->depthWrite = false;
    TriMesh* w = tri_mesh_new(tri_plane_geometry_new(8.6f, 24.6f, 1, 1), water);
    w->rotation.x = -PI / 2;
    w->position = tri_vec3(-4.5f, -0.32f, 0);
    w->receiveShadow = true;
    tri_object3d_add(scene, w);
}

static void build_lights(void) {
    /* the low evening sun, through the west windows */
    sun = tri_directional_light_new(0xffc98a, 6.5f * sunStrength);
    TriVector3 dir = tri_vec3_normalize(tri_vec3(-0.873f, 0.29f, -0.405f));
    sun->position = tri_vec3_multiply_scalar(dir, 40.0f);
    sun->castShadow = true;
    TriOrthographicCamera* sc = (TriOrthographicCamera*)sun->shadow->camera;
    sc->left = -30; sc->right = 30; sc->top = 30; sc->bottom = -30;
    sc->near = 5; sc->far = 90;
    sun->shadow->mapSize = tri_vec2(2048, 2048);
    sun->shadow->bias = -0.0005f;
    sun->shadow->normalBias = 0.03f;
    sun->shadow->lightSize = 0.03f;
    sun->shadow->maxRadius = 24;
    sun->shadow->autoUpdate = false;   /* static level: rendered once, and when the sun changes */
    sun->shadow->needsUpdate = true;
    tri_object3d_add(scene, sun);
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
        float pw = fminf(360, W - 24), ph = 330, px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
        tri_ui_rect(px, py, pw, ph, 18, 0x11161c, 0.88f);
        tri_ui_text(px + 24, py + 20, 26, 0xf4efe6, 1, "Paused");
        float y = py + 72, rowH = 44, rw = pw - 32;
        if (tri_ui_slider("Sun", &sunStrength, 0, 2, px + 16, y, rw, rowH)) sun->intensity = 6.5f * sunStrength;
        y += rowH + 4;
        if (tri_ui_slider("Exposure (EV)", &exposureEV, -2, 2, px + 16, y, rw, rowH)) autoExposure->compensation = exposureEV;
        y += rowH + 20;
        resumeHovered = tri_ui_hovered(px + 16, y, rw, 48);
        if (tri_ui_button("Resume", px + 16, y, rw, 48)) {
            if (touch.active) mode = MODE_PLAYING;
            else tri_pointer_lock_controls_lock(controls);
        }
        y += 60;
        if (tri_ui_button("Back to title", px + 16, y, rw, 40)) {
            mode = MODE_TITLE;
            reset_player();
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

static void on_unlock(TriPointerLockControls* c, void* user) {
    (void)c; (void)user;
    if (mode == MODE_PLAYING) mode = MODE_PAUSED;
    keyCount = 0;
}

static void on_event(const TriEvent* e, void* user) {
    (void)user;
    if (touch_event(e)) return;
    switch (e->type) {
    case TRI_EVENT_KEY_DOWN: set_key(e->code, true); break;
    case TRI_EVENT_KEY_UP: set_key(e->code, false); break;
    case TRI_EVENT_POINTER_DOWN:
        if (e->pointerId > 0) break;   /* touches never ask for pointer lock */
        if (!controls->isLocked && e->button == 0 && (mode == MODE_TITLE || resumeHovered || !tri_ui_wants_pointer()))
            tri_pointer_lock_controls_lock(controls);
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

static void animate(double time, void* user) {
    (void)user;
    tri_timer_update(&timer, time);
    float delta = fminf(0.05f, tri_timer_get_delta(&timer));
    titleTime += delta;
    if (mode == MODE_TITLE) {
        title_camera(titleTime);
    } else if (mode == MODE_PLAYING) {
        float dt = delta / STEPS_PER_FRAME;
        for (int i = 0; i < STEPS_PER_FRAME; i++) {
            player_controls(dt);
            update_player(dt);
        }
        if (camera->position.y < -10) reset_player();
    }
    tri_renderer_render(renderer, scene, camera);
    if (showUi) draw_ui();
}

int main(void) {
    const char* uiParam = tri_url_search_param("ui");
    showUi = !(uiParam && strcmp(uiParam, "0") == 0);

    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true, .outputBufferType = TRI_HALF_FLOAT_TYPE });
    /* phones: cap the pixel ratio, the scene is fill-rate heavy */
    tri_renderer_set_pixel_ratio(renderer, fminf(tri_window_device_pixel_ratio(), 1.5f));
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: afterlight");
    renderer->shadowMap.enabled = true;
    renderer->shadowMap.type = TRI_PCSS_SHADOW_MAP;
    renderer->toneMapping = TRI_AGX_TONE_MAPPING;

    scene = tri_scene_new();
    scene->background = tri_color_rgb(2.2f, 1.6f, 1.1f);   /* warm evening sky, HDR */
    scene->hasBackground = true;

    camera = tri_perspective_camera_new(70, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.05f, 200);
    camera->rotation.order = TRI_EULER_YXZ;

    level = tri_group_new();
    tri_object3d_add(scene, level);
    TriTexture* lightMap = NULL;
    if (load_charts() && (lightMap = load_light_map())) {
        build_level(lightMap);
        build_water();
    } else {
        contentMissing = true;
        fprintf(stderr, "%s\n", "afterlight: content missing, run tools/afterlight/fetch_content.py");
    }
    build_lights();
    const char* sunParam = tri_url_search_param("sun");
    if (sunParam) { sunStrength = (float)atof(sunParam); sun->intensity = 6.5f * sunStrength; }
    const char* lmParam = tri_url_search_param("lm");
    if (lmParam) for (int i = 0; i < S_COUNT; i++) if (surfaces[i].material) surfaces[i].material->lightMapIntensity *= (float)atof(lmParam);

    autoExposure = tri_auto_exposure_pass_new();
    autoExposure->key = 0.14f;
    bloom = tri_unreal_bloom_pass_new(tri_vec2((float)tri_window_inner_width(), (float)tri_window_inner_height()), 0.08f, 0.3f, 2.5f);
    void* effects[2] = { autoExposure, bloom };
    const char* fx = tri_url_search_param("fx");   /* fx=0: no effects, fx=1: exposure only */
    tri_renderer_set_effects(renderer, effects, fx ? atoi(fx) : 2);

    worldOctree = tri_octree_new();
    tri_octree_from_graph_node(worldOctree, level);

    controls = tri_pointer_lock_controls_new(camera);
    controls->onLock = on_lock;
    controls->onUnlock = on_unlock;
    reset_player();

    timer = tri_timer();
    tri_window_add_event_listener(on_event, NULL);
    tri_window_add_resize_listener(on_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
