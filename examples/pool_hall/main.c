/*
    pool_hall -- trident's own demo scene (Phase 1 of the Afterlight roadmap): a walkable
    greybox indoor swimming hall, built entirely in code.

    Sun light falls through arched windows (Shape + holes, ExtrudeGeometry) onto a tiled deck
    and pool; columns, a balcony with stairs, a filter room and showers sit around it. The
    player is a Capsule colliding against an Octree of the level (like three.js's games_fps),
    with PointerLockControls for mouse look. The overlay UI draws the title card, the hint
    line and the pause menu.

    Click to enter. WASD to move, Shift to run, Space to jump, Esc for the menu.
    ?ui=0 hides the overlay (the pixel test does this).
*/
#include "trident.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846f

/* hall interior: x in [-HALL_W/2, HALL_W/2], z in [-HALL_L/2, HALL_L/2], floor at y = 0 */
#define HALL_W 20.0f
#define HALL_L 34.0f
#define HALL_H 8.0f
#define WALL_T 0.4f
#define POOL_W 10.0f
#define POOL_L 25.0f
#define POOL_D 1.8f

#define GRAVITY 30.0f
#define STEPS_PER_FRAME 5

typedef enum Mode { MODE_TITLE, MODE_PLAYING, MODE_PAUSED } Mode;

static TriRenderer* renderer;
static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriPointerLockControls* controls;
static TriDirectionalLight* sun;
static TriHemisphereLight* sky;
static TriOctree* worldOctree;
static TriLineSegments* octreeHelper;
static TriGroup* level;   /* collidable geometry */
static TriTimer timer;
static TriStats* stats;

static Mode mode = MODE_TITLE;
static bool showUi = true;
static TriCapsule player;
static TriVector3 playerVelocity;
static bool playerOnFloor;
static double titleTime;

/* settings (pause menu) */
static bool softShadows = true;
static bool showOctree = false;
static float sunAngle = 0.3f;      /* 0..1 along the sun's arc */
static float exposure = 1.15f;
static bool resumeHovered;

/* keyStates[event.code] */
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
/* Materials and procedural textures                                           */
/* -------------------------------------------------------------------------- */

static float hash2(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}

/* Square tiles with grout: `tiles` tiles across one texture repeat (one meter). */
static TriTexture* tile_texture(int size, int tiles, float grout, uint8_t groutShade) {
    uint8_t* px = (uint8_t*)malloc((size_t)size * size * 4);
    int cell = size / tiles;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int tx = x / cell, ty = y / cell;
            float fx = (float)(x % cell) / cell, fy = (float)(y % cell) / cell;
            bool isGrout = fx < grout || fy < grout;
            float v = isGrout ? groutShade / 255.0f : 0.86f + 0.12f * hash2(tx, ty);
            /* a faint bevel toward the grout */
            if (!isGrout) {
                float e = fminf(fminf(fx - grout, 1 - fx), fminf(fy - grout, 1 - fy));
                if (e < 0.04f) v *= 0.93f + 0.07f * (e / 0.04f);
            }
            uint8_t c = (uint8_t)(fminf(v, 1.0f) * 255.0f);
            uint8_t* p = px + ((size_t)y * size + x) * 4;
            p[0] = p[1] = p[2] = c;
            p[3] = 255;
        }
    }
    TriTexture* t = tri_data_texture_new(px, size, size, TRI_RGBA_FORMAT, TRI_UNSIGNED_BYTE_TYPE);
    free(px);
    t->wrapS = t->wrapT = TRI_REPEAT_WRAPPING;
    t->colorSpace = TRI_SRGB_COLOR_SPACE;
    t->generateMipmaps = true;
    t->minFilter = TRI_LINEAR_MIPMAP_LINEAR_FILTER;
    t->magFilter = TRI_LINEAR_FILTER;
    t->anisotropy = 8;
    t->needsUpdate = true;
    return t;
}

static TriMeshStandardMaterial* standard(uint32_t color, float roughness, TriTexture* map) {
    TriMeshStandardMaterial* m = tri_mesh_standard_material_new();
    m->color = tri_color_hex(color);
    m->roughness = roughness;
    m->map = map;
    return m;
}

static TriMeshStandardMaterial *deckTile, *poolTile, *plaster, *concrete, *stone, *darkMetal, *glassLamp, *water, *woodBench;

/* -------------------------------------------------------------------------- */
/* Geometry helpers                                                            */
/* -------------------------------------------------------------------------- */

/* BoxGeometry whose uvs are in meters on every face, so tile textures line up at one repeat per meter. */
static TriBufferGeometry* box_m(float w, float h, float d) {
    TriBufferGeometry* g = tri_box_geometry_new(w, h, d, 1, 1, 1);
    TriBufferAttribute* uv = tri_buffer_geometry_get_attribute(g, "uv");
    float* a = (float*)uv->array;
    const float dims[6][2] = { { d, h }, { d, h }, { w, d }, { w, d }, { w, h }, { w, h } };
    for (int f = 0; f < 6; f++)
        for (int v = 0; v < 4; v++) {
            a[(f * 4 + v) * 2 + 0] *= dims[f][0];
            a[(f * 4 + v) * 2 + 1] *= dims[f][1];
        }
    uv->needsUpdate = true;
    return g;
}

static TriMesh* add_mesh(void* parent, TriBufferGeometry* g, void* material, float x, float y, float z) {
    TriMesh* m = tri_mesh_new(g, material);
    m->position = tri_vec3(x, y, z);
    m->castShadow = true;
    m->receiveShadow = true;
    tri_object3d_add(parent, m);
    return m;
}

/* An axis-aligned box from its min / max corners. */
static TriMesh* add_box(void* parent, void* material, float x0, float y0, float z0, float x1, float y1, float z1) {
    return add_mesh(parent, box_m(x1 - x0, y1 - y0, z1 - z0), material, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f);
}

/* Arched window outline (a hole in a wall shape): straight jambs, semicircular head. */
static TriPath* arched_hole(float cx, float sill, float width, float springHeight) {
    float r = width * 0.5f;
    TriPath* p = tri_path_new();
    tri_path_move_to(p, cx - r, sill);
    tri_path_line_to(p, cx + r, sill);
    tri_path_line_to(p, cx + r, springHeight);
    tri_path_absarc(p, cx, springHeight, r, 0, PI, false);
    tri_path_line_to(p, cx - r, sill);
    return p;
}

/* A long side wall with six arched windows, extruded WALL_T thick. side = +1 (east) or -1 (west). */
static void build_side_wall(int side) {
    TriShape* wall = tri_shape_new();
    float h = HALL_L * 0.5f + WALL_T;
    tri_path_move_to(wall, -h, 0);
    tri_path_line_to(wall, h, 0);
    tri_path_line_to(wall, h, HALL_H);
    tri_path_line_to(wall, -h, HALL_H);
    tri_path_line_to(wall, -h, 0);
    for (int i = 0; i < 6; i++) {
        float cz = -12.5f + 5.0f * i;
        tri_shape_add_hole(wall, arched_hole(cz, 3.0f, 2.4f, 5.4f));
    }
    TriExtrudeGeometryOptions o = tri_extrude_geometry_options();
    o.depth = WALL_T;
    o.bevelEnabled = false;
    o.curveSegments = 16;
    TriBufferGeometry* g = tri_extrude_geometry_new(wall, &o);
    tri_path_dispose(wall);
    TriMesh* m = add_mesh(level, g, plaster, 0, 0, 0);
    /* shape x -> world z, extrusion -> world x */
    if (side > 0) {
        m->rotation.y = -PI / 2;            /* extrusion +z -> -x */
        m->position.x = HALL_W * 0.5f + WALL_T;
    } else {
        m->rotation.y = PI / 2;             /* extrusion +z -> +x */
        m->position.x = -HALL_W * 0.5f - WALL_T;
    }

    /* window sills */
    for (int i = 0; i < 6; i++) {
        float cz = -12.5f + 5.0f * i;
        float x = side * (HALL_W * 0.5f + WALL_T * 0.5f);
        add_box(level, stone, x - 0.35f, 2.9f, cz - 1.3f, x + 0.35f, 3.0f, cz + 1.3f);
    }
}

/* -------------------------------------------------------------------------- */
/* The hall                                                                    */
/* -------------------------------------------------------------------------- */

static void build_hall(void) {
    float hw = HALL_W * 0.5f, hl = HALL_L * 0.5f;
    float pw = POOL_W * 0.5f, pl = POOL_L * 0.5f;

    /* deck: a slab with the pool cut out (Shape + hole, extruded down 0.3 m) */
    TriShape* deck = tri_shape_new();
    tri_path_move_to(deck, -hw, -hl);
    tri_path_line_to(deck, hw, -hl);
    tri_path_line_to(deck, hw, hl);
    tri_path_line_to(deck, -hw, hl);
    tri_path_line_to(deck, -hw, -hl);
    TriPath* hole = tri_path_new();
    tri_path_move_to(hole, -pw, -pl);
    tri_path_line_to(hole, pw, -pl);
    tri_path_line_to(hole, pw, pl);
    tri_path_line_to(hole, -pw, pl);
    tri_path_line_to(hole, -pw, -pl);
    tri_shape_add_hole(deck, hole);
    TriExtrudeGeometryOptions o = tri_extrude_geometry_options();
    o.depth = 0.3;
    o.bevelEnabled = false;
    TriMesh* deckMesh = add_mesh(level, tri_extrude_geometry_new(deck, &o), deckTile, 0, -0.3f, 0);
    tri_path_dispose(deck);
    deckMesh->rotation.x = -PI / 2;   /* shape y -> -z, extrusion -> +y */
    deckMesh->castShadow = false;

    /* pool basin: floor and four walls lining the hole */
    add_box(level, poolTile, -pw, -POOL_D - 0.3f, -pl, pw, -POOL_D, pl);
    add_box(level, poolTile, -pw - 0.3f, -POOL_D, -pl - 0.3f, -pw, -0.3f, pl + 0.3f);
    add_box(level, poolTile, pw, -POOL_D, -pl - 0.3f, pw + 0.3f, -0.3f, pl + 0.3f);
    add_box(level, poolTile, -pw, -POOL_D, -pl - 0.3f, pw, -0.3f, -pl);
    add_box(level, poolTile, -pw, -POOL_D, pl, pw, -0.3f, pl + 0.3f);

    /* coping stones around the rim */
    TriBufferGeometry* copingLong = tri_rounded_box_geometry_new(0.45f, 0.08f, POOL_L + 0.9f, 2, 0.03f);
    TriBufferGeometry* copingShort = tri_rounded_box_geometry_new(POOL_W, 0.08f, 0.45f, 2, 0.03f);
    add_mesh(level, copingLong, stone, -pw - 0.225f, 0.04f, 0);
    add_mesh(level, copingLong, stone, pw + 0.225f, 0.04f, 0);
    add_mesh(level, copingShort, stone, 0, 0.04f, -pl - 0.225f);
    add_mesh(level, copingShort, stone, 0, 0.04f, pl + 0.225f);

    /* water (not collidable) */
    TriMesh* waterMesh = tri_mesh_new(tri_plane_geometry_new(POOL_W, POOL_L, 1, 1), water);
    waterMesh->rotation.x = -PI / 2;
    waterMesh->position.y = -0.22f;
    /* VSM renders shadow receivers into the shadow map (like three.js), so a receiving water
       surface would shadow the pool floor under it; the floor shows the sun patches instead */
    waterMesh->receiveShadow = false;
    tri_object3d_add(scene, waterMesh);

    /* side walls with arched windows */
    build_side_wall(1);
    build_side_wall(-1);

    /* end walls with a door in the middle (three boxes each) */
    for (int s = -1; s <= 1; s += 2) {
        float z0 = s > 0 ? hl : -hl - WALL_T, z1 = z0 + WALL_T;
        add_box(level, plaster, -hw - WALL_T, 0, z0, -0.8f, HALL_H, z1);
        add_box(level, plaster, 0.8f, 0, z0, hw + WALL_T, HALL_H, z1);
        add_box(level, plaster, -0.8f, 2.4f, z0, 0.8f, HALL_H, z1);
    }

    /* ceiling and beams */
    add_box(level, plaster, -hw - WALL_T, HALL_H, -hl - WALL_T, hw + WALL_T, HALL_H + 0.4f, hl + WALL_T);
    for (int i = 0; i < 7; i++) {
        float z = -15.0f + 5.0f * i;
        add_box(level, concrete, -hw, HALL_H - 0.6f, z - 0.2f, hw, HALL_H, z + 0.2f);
    }

    /* columns along both decks */
    TriBufferGeometry* shaft = tri_cylinder_geometry_new(0.3f, 0.34f, HALL_H - 0.9f, 24, 1, false, 0, 2 * PI);
    TriBufferGeometry* cap = tri_rounded_box_geometry_new(0.9f, 0.3f, 0.9f, 2, 0.05f);
    for (int s = -1; s <= 1; s += 2)
        for (int i = 0; i < 7; i++) {
            float x = s * 8.0f, z = -15.0f + 5.0f * i;
            add_mesh(level, shaft, concrete, x, (HALL_H - 0.9f) * 0.5f + 0.3f, z);
            add_mesh(level, cap, concrete, x, 0.15f, z);
            add_mesh(level, cap, concrete, x, HALL_H - 0.45f, z);
        }

    /* starting blocks at the north end */
    TriBufferGeometry* block = tri_rounded_box_geometry_new(0.55f, 0.7f, 0.6f, 3, 0.06f);
    for (int i = 0; i < 4; i++) add_mesh(level, block, stone, -3.75f + 2.5f * i, 0.35f, pl + 0.75f);

    /* ladders: two rails each, bent over the coping (torus arcs) */
    TriBufferGeometry* rail = tri_cylinder_geometry_new(0.03f, 0.03f, 1.6f, 12, 1, false, 0, 2 * PI);
    TriBufferGeometry* bend = tri_torus_geometry_new(0.25f, 0.03f, 8, 16, PI);
    for (int c = 0; c < 4; c++) {
        float x = (c & 1) ? pw - 0.05f : -pw + 0.05f;
        float z = (c & 2) ? pl - 2.5f : -pl + 2.5f;
        for (int r = -1; r <= 1; r += 2) {
            TriMesh* m = add_mesh(scene, rail, darkMetal, x, -0.6f, z + r * 0.25f);
            (void)m;
            TriMesh* b = add_mesh(scene, bend, darkMetal, x + ((c & 1) ? 0.25f : -0.25f), 0.2f, z + r * 0.25f);
            b->rotation.y = 0;
            b->scale = tri_vec3(1, 1, 1);
        }
    }

    /* balcony over the south end, with stairs up the west side */
    float by = 3.2f, bz0 = -hl, bz1 = -13.0f;
    add_box(level, concrete, -hw, by - 0.3f, bz0, hw, by, bz1);
    /* balustrade: a low wall with a handrail */
    add_box(level, plaster, -hw + 1.4f, by, bz1 - 0.15f, hw, by + 0.9f, bz1);
    add_box(level, darkMetal, -hw + 1.4f, by + 0.9f, bz1 - 0.2f, hw, by + 0.98f, bz1 + 0.05f);
    /* stairs: 16 risers of 0.2 m along the west wall, rising toward the balcony */
    int steps = 16;
    float riser = by / steps, tread = 0.42f;
    float sx0 = -hw, sx1 = -hw + 1.3f;
    float stairTop = bz1;                  /* the top step meets the balcony edge */
    for (int i = 0; i < steps; i++) {
        float zFar = stairTop + (steps - i) * tread, zNear = zFar - tread;
        add_box(level, concrete, sx0, 0, zNear, sx1, riser * (i + 1), zFar);
    }
    /* stair handrail posts */
    TriBufferGeometry* post = tri_cylinder_geometry_new(0.025f, 0.025f, 0.95f, 8, 1, false, 0, 2 * PI);
    for (int i = 0; i < steps; i += 3) {
        float z = stairTop + (steps - i) * tread - tread * 0.5f;
        add_mesh(scene, post, darkMetal, sx1 - 0.05f, riser * (i + 1) + 0.47f, z);
    }

    /* benches along the east deck */
    TriBufferGeometry* seat = tri_rounded_box_geometry_new(0.45f, 0.08f, 2.4f, 2, 0.03f);
    TriBufferGeometry* leg = tri_rounded_box_geometry_new(0.4f, 0.42f, 0.08f, 2, 0.02f);
    for (int i = 0; i < 3; i++) {
        float z = -7.5f + 7.5f * i;
        add_mesh(level, seat, woodBench, 9.3f, 0.46f, z);
        add_mesh(level, leg, darkMetal, 9.3f, 0.21f, z - 1.0f);
        add_mesh(level, leg, darkMetal, 9.3f, 0.21f, z + 1.0f);
    }

    /* hanging lamps: lathe shades on thin cords */
    TriVector2 shadeProfile[6] = {
        { 0.02f, 0.0f }, { 0.08f, -0.02f }, { 0.22f, -0.18f }, { 0.36f, -0.36f }, { 0.38f, -0.40f }, { 0.36f, -0.41f } };
    TriBufferGeometry* shade = tri_lathe_geometry_new(shadeProfile, 6, 32, 0, 2 * PI);
    TriBufferGeometry* cord = tri_cylinder_geometry_new(0.008f, 0.008f, 2.0f, 6, 1, false, 0, 2 * PI);
    TriBufferGeometry* bulb = tri_icosahedron_geometry_new(0.09f, 2);
    for (int s = -1; s <= 1; s += 2)
        for (int i = 0; i < 5; i++) {
            float x = s * 3.0f, z = -10.0f + 5.0f * i;
            TriMesh* sh = tri_mesh_new(shade, darkMetal);
            sh->position = tri_vec3(x, 5.4f, z);
            sh->castShadow = true;
            tri_object3d_add(scene, sh);
            TriMesh* c = tri_mesh_new(cord, darkMetal);
            c->position = tri_vec3(x, 6.4f, z);
            tri_object3d_add(scene, c);
            TriMesh* b = tri_mesh_new(bulb, glassLamp);
            b->position = tri_vec3(x, 5.1f, z);
            tri_object3d_add(scene, b);
        }
}

/* Filter room (north) and showers (south), reached through the end-wall doors. */
static void build_rooms(void) {
    float hl = HALL_L * 0.5f;
    for (int s = -1; s <= 1; s += 2) {
        float zIn = s > 0 ? hl + WALL_T : -hl - WALL_T;   /* inner face of the end wall */
        float zOut = zIn + s * 6.0f;
        float z0 = fminf(zIn, zOut), z1 = fmaxf(zIn, zOut);
        add_box(level, s > 0 ? concrete : deckTile, -4, -0.3f, z0, 4, 0, z1);            /* floor */
        add_box(level, plaster, -4.4f, 0, z0, -4, 3.2f, z1);                            /* walls */
        add_box(level, plaster, 4, 0, z0, 4.4f, 3.2f, z1);
        add_box(level, plaster, -4.4f, 0, s > 0 ? z1 : z0 - 0.4f, 4.4f, 3.2f, s > 0 ? z1 + 0.4f : z0);
        add_box(level, plaster, -4.4f, 3.2f, z0, 4.4f, 3.6f, z1);                       /* ceiling */
        TriPointLight* lamp = tri_point_light_new(s > 0 ? 0xffd9a8 : 0xcfe8ff, 6, 10, 2);
        lamp->position = tri_vec3(0, 2.8f, (z0 + z1) * 0.5f);
        tri_object3d_add(scene, lamp);
    }
    /* filter room: two sand filter tanks, a pump and pipes */
    TriBufferGeometry* tank = tri_cylinder_geometry_new(0.7f, 0.7f, 2.0f, 32, 1, false, 0, 2 * PI);
    TriBufferGeometry* dome = tri_sphere_geometry_new(0.7f, 32, 12, 0, 2 * PI, 0, PI / 2);
    for (int i = -1; i <= 1; i += 2) {
        add_mesh(level, tank, darkMetal, i * 2.2f, 1.0f, hl + 3.8f);
        add_mesh(scene, dome, darkMetal, i * 2.2f, 2.0f, hl + 3.8f);
    }
    add_box(level, darkMetal, -0.5f, 0, hl + 4.6f, 0.5f, 0.8f, hl + 5.6f);
    TriBufferGeometry* pipe = tri_cylinder_geometry_new(0.08f, 0.08f, 4.4f, 12, 1, false, 0, 2 * PI);
    TriMesh* p = add_mesh(scene, pipe, stone, 0, 2.6f, hl + 3.8f);
    p->rotation.z = PI / 2;
    /* showers: poles with heads along both walls, and a drain channel */
    TriBufferGeometry* pole = tri_cylinder_geometry_new(0.03f, 0.03f, 2.2f, 10, 1, false, 0, 2 * PI);
    TriBufferGeometry* head = tri_cylinder_geometry_new(0.12f, 0.06f, 0.06f, 16, 1, false, 0, 2 * PI);
    for (int s = -1; s <= 1; s += 2)
        for (int i = 0; i < 3; i++) {
            float x = s * 3.7f, z = -hl - 1.6f - 1.6f * i;
            add_mesh(scene, pole, darkMetal, x, 1.1f, z);
            add_mesh(scene, head, darkMetal, x - s * 0.15f, 2.2f, z);
        }
    add_box(level, stone, -0.15f, -0.02f, -hl - 6.2f, 0.15f, 0.005f, -hl - 0.6f);
}

/* -------------------------------------------------------------------------- */
/* Lighting                                                                    */
/* -------------------------------------------------------------------------- */

static void update_sun(void) {
    /* the sun travels across the east sky; sunAngle 0..1 maps to an arc in front of the east windows */
    float a = 0.25f + sunAngle * 0.9f;
    float elevation = 0.28f + 0.42f * sinf(sunAngle * PI);
    sun->position = tri_vec3(cosf(elevation) * 30.0f, sinf(elevation) * 30.0f, cosf(a * PI) * 12.0f);
    float warm = 1.0f - sinf(sunAngle * PI);
    sun->color = tri_color_rgb(1.0f, 0.93f - 0.12f * warm, 0.82f - 0.25f * warm);
    sun->intensity = 5.0f;
}

static void build_lights(void) {
    sky = tri_hemisphere_light_new(0xbcd8ff, 0x8d9aa3, 1.3f);
    sky->position = tri_vec3(0, 10, 0);
    tri_object3d_add(scene, sky);

    sun = tri_directional_light_new(0xffffff, 4);
    sun->castShadow = true;
    TriOrthographicCamera* sc = (TriOrthographicCamera*)sun->shadow->camera;
    sc->left = -24; sc->right = 24; sc->top = 24; sc->bottom = -24;
    sc->near = 1; sc->far = 80;
    sun->shadow->mapSize = tri_vec2(2048, 2048);
    sun->shadow->bias = -0.0004f;
    sun->shadow->normalBias = 0.02f;
    sun->shadow->radius = 3;
    sun->shadow->blurSamples = 12;
    tri_object3d_add(scene, sun);
    update_sun();
}

/* -------------------------------------------------------------------------- */
/* Player (capsule vs octree, as in three.js games_fps)                        */
/* -------------------------------------------------------------------------- */

static void reset_player(void) {
    player = tri_capsule(tri_vec3(0, 0.35f, 15.2f), tri_vec3(0, 1.6f, 15.2f), 0.35f);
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
    /* in the water: slower, floaty */
    bool inWater = player.start.y < -0.2f && fabsf(player.start.x) < POOL_W * 0.5f && fabsf(player.start.z) < POOL_L * 0.5f;
    float damping = expf((inWater ? -6.0f : -4.0f) * dt) - 1;
    if (!playerOnFloor) {
        playerVelocity.y -= (inWater ? GRAVITY * 0.15f : GRAVITY) * dt;
        damping *= inWater ? 0.6f : 0.1f;
    }
    playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, playerVelocity, damping);
    tri_capsule_translate(&player, tri_vec3_multiply_scalar(playerVelocity, dt));
    player_collisions();
    camera->position = player.end;
}

static TriVector3 forward_vector(void) {
    TriVector3 d = tri_object3d_get_world_direction(camera);
    d.y = 0;
    return tri_vec3_normalize(d);
}

static void player_controls(float dt) {
    bool inWater = player.start.y < -0.2f;
    float speed = (playerOnFloor ? 25.0f : 8.0f) * (key("ShiftLeft") || key("ShiftRight") ? 1.8f : 1.0f);
    if (inWater) speed = 9.0f;
    float speedDelta = dt * speed;
    TriVector3 fwd = forward_vector();
    TriVector3 side = tri_vec3_cross(fwd, camera->up);
    if (key("KeyW") || key("ArrowUp")) playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, fwd, speedDelta);
    if (key("KeyS") || key("ArrowDown")) playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, fwd, -speedDelta);
    if (key("KeyA") || key("ArrowLeft")) playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, side, -speedDelta);
    if (key("KeyD") || key("ArrowRight")) playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, side, speedDelta);
    if (key("Space")) {
        if (playerOnFloor) playerVelocity.y = 9;
        else if (inWater) playerVelocity.y = fmaxf(playerVelocity.y, 3.5f);   /* swim up */
    }
}

/* -------------------------------------------------------------------------- */
/* Title camera                                                                */
/* -------------------------------------------------------------------------- */

static void title_camera(double t) {
    float s = (float)(t * 0.05);
    float z = 9.0f - 14.0f * (0.5f + 0.5f * sinf(s));
    camera->position = tri_vec3(-6.5f + 1.5f * sinf(s * 1.3f), 2.4f + 0.6f * sinf(s * 0.7f), z + 4.0f);
    tri_object3d_look_at(camera, 2.0f, 0.6f, z - 6.0f);
}

/* -------------------------------------------------------------------------- */
/* Overlay UI                                                                  */
/* -------------------------------------------------------------------------- */

static void draw_ui(void) {
    float W = (float)tri_window_inner_width(), H = (float)tri_window_inner_height();
    resumeHovered = false;
    if (mode == MODE_TITLE) {
        float scale = fminf(1.0f, W / 900.0f);
        tri_ui_rect(0, 0, W, H, 0, 0x05080c, 0.25f);
        float tsize = 64 * scale;
        tri_ui_text(48 * scale, H * 0.62f, 15 * scale, 0x9fe3d6, 0.9f, "TRIDENT  /  PHASE 1");
        tri_ui_text(44 * scale, H * 0.62f + 24 * scale, tsize, 0xf4efe6, 1, "The Pool Hall");
        tri_ui_text(48 * scale, H * 0.62f + 24 * scale + tri_ui_line_height(tsize), 18 * scale, 0xdcd6cc, 0.85f,
                    "A walkable greybox, written in C with trident.");
        float pulse = 0.55f + 0.45f * sinf((float)titleTime * 3.0f);
        tri_ui_text(48 * scale, H - 64 * scale, 20 * scale, 0xffffff, pulse, "Click to enter");
        tri_ui_text_aligned(0, H - 60 * scale, W - 40 * scale, 14 * scale, TRI_UI_ALIGN_RIGHT, 0xdcd6cc, 0.7f,
                            "WASD move  /  Shift run  /  Space jump  /  Esc menu");
    } else if (mode == MODE_PLAYING) {
        /* crosshair */
        tri_ui_rect(W * 0.5f - 2, H * 0.5f - 2, 4, 4, 2, 0xffffff, 0.7f);
    } else {
        tri_ui_rect(0, 0, W, H, 0, 0x05080c, 0.45f);
        float pw = 360, ph = 400, px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
        tri_ui_rect(px, py, pw, ph, 18, 0x11161c, 0.88f);
        tri_ui_text(px + 24, py + 20, 26, 0xf4efe6, 1, "Paused");
        float y = py + 72, rowH = 44, rw = pw - 32;
        if (tri_ui_toggle("Soft shadows (VSM)", &softShadows, px + 16, y, rw, rowH)) {
            renderer->shadowMap.type = softShadows ? TRI_VSM_SHADOW_MAP : TRI_PCF_SHADOW_MAP;
        }
        y += rowH + 4;
        if (tri_ui_toggle("Show collision octree", &showOctree, px + 16, y, rw, rowH)) {
            if (octreeHelper) octreeHelper->visible = showOctree;
        }
        y += rowH + 4;
        if (tri_ui_slider("Sun", &sunAngle, 0, 1, px + 16, y, rw, rowH)) update_sun();
        y += rowH + 4;
        if (tri_ui_slider("Exposure", &exposure, 0.3f, 2.0f, px + 16, y, rw, rowH)) renderer->toneMappingExposure = exposure;
        y += rowH + 20;
        float bw = rw;
        resumeHovered = tri_ui_hovered(px + 16, y, bw, 48);
        if (tri_ui_button("Resume", px + 16, y, bw, 48)) tri_pointer_lock_controls_lock(controls);
        y += 60;
        if (tri_ui_button("Back to title", px + 16, y, bw, 40)) {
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
    keyCount = 0;   /* keys held while the menu opens would stick */
}

static void on_event(const TriEvent* e, void* user) {
    (void)user;
    switch (e->type) {
    case TRI_EVENT_KEY_DOWN: set_key(e->code, true); break;
    case TRI_EVENT_KEY_UP: set_key(e->code, false); break;
    case TRI_EVENT_POINTER_DOWN:
        /* the browser grants pointer lock from inside a click, so ask on press */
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
    tri_stats_update(stats);
}

int main(void) {
    const char* uiParam = tri_url_search_param("ui");
    showUi = !(uiParam && strcmp(uiParam, "0") == 0);

    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, fminf(tri_window_device_pixel_ratio(), 2.0f));
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: the pool hall");
    renderer->shadowMap.enabled = true;
    renderer->shadowMap.type = TRI_VSM_SHADOW_MAP;
    renderer->toneMapping = TRI_ACES_FILMIC_TONE_MAPPING;
    renderer->toneMappingExposure = exposure;

    scene = tri_scene_new();
    scene->background = tri_color_hex(0xa9c7de);
    scene->hasBackground = true;

    camera = tri_perspective_camera_new(70, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.05f, 200);
    camera->rotation.order = TRI_EULER_YXZ;

    TriTexture* smallTiles = tile_texture(512, 8, 0.05f, 150);
    TriTexture* bigTiles = tile_texture(512, 4, 0.03f, 120);
    deckTile = standard(0xe9e5dc, 0.55f, bigTiles);
    poolTile = standard(0x6fb4d6, 0.4f, smallTiles);
    plaster = standard(0xe8e1d4, 0.92f, NULL);
    concrete = standard(0xb9b4aa, 0.85f, NULL);
    stone = standard(0xf3f0ea, 0.6f, NULL);
    darkMetal = standard(0x3a4048, 0.45f, NULL);
    darkMetal->metalness = 0.6f;
    woodBench = standard(0x9a6b45, 0.7f, NULL);
    glassLamp = standard(0xfff1d6, 0.3f, NULL);
    glassLamp->emissive = tri_color_hex(0xffe2b0);
    glassLamp->emissiveIntensity = 2.0f;
    water = standard(0x3aa0c8, 0.08f, NULL);
    water->transparent = true;
    water->opacity = 0.55f;
    water->depthWrite = false;

    level = tri_group_new();
    tri_object3d_add(scene, level);
    build_hall();
    build_rooms();
    build_lights();

    worldOctree = tri_octree_new();
    tri_octree_from_graph_node(worldOctree, level);
    octreeHelper = tri_octree_helper_new(worldOctree, 0xffd24a);
    octreeHelper->visible = false;
    tri_object3d_add(scene, octreeHelper);

    controls = tri_pointer_lock_controls_new(camera);
    controls->onLock = on_lock;
    controls->onUnlock = on_unlock;
    reset_player();

    timer = tri_timer();
    stats = tri_stats_new();
    tri_window_add_event_listener(on_event, NULL);
    tri_window_add_resize_listener(on_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
