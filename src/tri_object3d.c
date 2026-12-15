/* tri_object3d.c -- Object3D, Scene, Group, Mesh, cameras and lights. */
#include "tri_internal.h"

/* -------------------------------------------------------------------------- */
/* Allocation and ids                                                          */
/* -------------------------------------------------------------------------- */

void* tri__alloc(size_t size) {
    void* p = calloc(1, size);
    if (!p) {
        TRI_LOG_ERROR("out of memory (%zu bytes)", size);
        abort();
    }
    return p;
}

void tri__free(void* ptr) { free(ptr); }

uint32_t tri__next_id(void) {
    static uint32_t next = 1;
    return next++;
}

/* -------------------------------------------------------------------------- */
/* Type checks                                                                 */
/* -------------------------------------------------------------------------- */

bool tri_is_object3d(const void* object) {
    return object && ((const TriObject3D*)object)->_magic == TRI_MAGIC_OBJECT3D;
}

TriObject3D* tri__as_object3d(void* object, const char* func) {
    if (!tri_is_object3d(object)) {
        TRI_LOG_ERROR("%s: argument is not an Object3D", func);
        return NULL;
    }
    return (TriObject3D*)object;
}

bool tri__is_camera(const TriObject3D* o) {
    return o->objectType == TRI_PERSPECTIVE_CAMERA || o->objectType == TRI_ORTHOGRAPHIC_CAMERA;
}

bool tri__is_light(const TriObject3D* o) {
    return o->objectType == TRI_AMBIENT_LIGHT || o->objectType == TRI_DIRECTIONAL_LIGHT ||
           o->objectType == TRI_POINT_LIGHT || o->objectType == TRI_SPOT_LIGHT ||
           o->objectType == TRI_HEMISPHERE_LIGHT || o->objectType == TRI_LIGHT_PROBE_GRID;
}

bool tri__is_mesh(const TriObject3D* o) {
    return o->objectType == TRI_MESH || o->objectType == TRI_INSTANCED_MESH || o->objectType == TRI_SKINNED_MESH ||
           o->objectType == TRI_LINE_SEGMENTS || o->objectType == TRI_LINE || o->objectType == TRI_CAMERA_HELPER ||
           o->objectType == TRI_SKELETON_HELPER;
}

/* -------------------------------------------------------------------------- */
/* Construction                                                                */
/* -------------------------------------------------------------------------- */

static void tri__object3d_init(TriObject3D* o, TriObjectType objectType, const char* type) {
    o->_magic = TRI_MAGIC_OBJECT3D;
    o->objectType = objectType;
    o->id = tri__next_id();
    o->type = type;
    o->up = tri_vec3(0, 1, 0); /* Object3D.DEFAULT_UP */
    o->position = tri_vec3(0, 0, 0);
    o->rotation = tri_euler(0, 0, 0, TRI_EULER_XYZ);
    o->quaternion = tri_quat_identity();
    o->scale = tri_vec3(1, 1, 1);
    o->matrix = tri_mat4_identity();
    o->matrixWorld = tri_mat4_identity();
    o->matrixAutoUpdate = true;
    o->matrixWorldAutoUpdate = true;
    o->matrixWorldNeedsUpdate = false;
    o->visible = true;
    o->frustumCulled = true;
    o->_syncedRotation = o->rotation;
    o->_syncedQuaternion = o->quaternion;
}

void* tri__object_new(size_t size, TriObjectType objectType, const char* type) {
    TriObject3D* o = (TriObject3D*)tri__alloc(size);
    tri__object3d_init(o, objectType, type);
    return o;
}

TriObject3D* tri_object3d_new(void) { return (TriObject3D*)tri__object_new(sizeof(TriObject3D), TRI_OBJECT3D, "Object3D"); }
TriGroup* tri_group_new(void) { return (TriGroup*)tri__object_new(sizeof(TriGroup), TRI_GROUP, "Group"); }

TriScene* tri_scene_new(void) {
    TriScene* s = (TriScene*)tri__object_new(sizeof(TriScene), TRI_SCENE, "Scene");
    s->backgroundIntensity = 1;
    s->environmentIntensity = 1;
    return s;
}

TriMesh* tri_mesh_new(TriBufferGeometry* geometry, void* material) {
    TriMesh* m = (TriMesh*)tri__object_new(sizeof(TriMesh), TRI_MESH, "Mesh");
    m->geometry = geometry;
    m->material = material ? tri__as_material(material, "tri_mesh_new") : NULL;
    return m;
}

static void tri__camera_init(TriCamera* c) {
    c->matrixWorldInverse = tri_mat4_identity();
    c->projectionMatrix = tri_mat4_identity();
    c->projectionMatrixInverse = tri_mat4_identity();
}

TriInstancedMesh* tri_instanced_mesh_new(TriBufferGeometry* geometry, void* material, int count) {
    TriInstancedMesh* m = (TriInstancedMesh*)tri__object_new(sizeof(TriInstancedMesh), TRI_INSTANCED_MESH, "InstancedMesh");
    m->geometry = geometry;
    m->material = material ? tri__as_material(material, "tri_instanced_mesh_new") : NULL;
    if (count < 0) count = 0;
    m->count = count;
    m->instanceMatrix = tri_instanced_buffer_attribute_new(NULL, count, 16);
    TriMatrix4 identity = tri_mat4_identity();
    for (int i = 0; i < count; i++) memcpy((float*)m->instanceMatrix->array + i * 16, identity.elements, sizeof(float) * 16);
    m->frustumCulled = false; /* trident does not cull yet; keep three.js semantics simple */
    return m;
}

TriLineSegments* tri_line_segments_new(TriBufferGeometry* geometry, void* material) {
    TriLineSegments* m = (TriLineSegments*)tri__object_new(sizeof(TriLineSegments), TRI_LINE_SEGMENTS, "LineSegments");
    m->geometry = geometry;
    m->material = material ? tri__as_material(material, "tri_line_segments_new") : NULL;
    return m;
}

TriLine* tri_line_new(TriBufferGeometry* geometry, void* material) {
    TriLine* m = (TriLine*)tri__object_new(sizeof(TriLine), TRI_LINE, "Line");
    m->geometry = geometry;
    m->material = material ? tri__as_material(material, "tri_line_new") : NULL;
    return m;
}

/* CameraHelper (three.js src/helpers/CameraHelper.js) */
static const char* tri__camera_helper_lines[25][2] = {
    { "n1", "n2" }, { "n2", "n4" }, { "n4", "n3" }, { "n3", "n1" },
    { "f1", "f2" }, { "f2", "f4" }, { "f4", "f3" }, { "f3", "f1" },
    { "n1", "f1" }, { "n2", "f2" }, { "n3", "f3" }, { "n4", "f4" },
    { "p", "n1" }, { "p", "n2" }, { "p", "n3" }, { "p", "n4" },
    { "u1", "u2" }, { "u2", "u3" }, { "u3", "u1" },
    { "c", "t" }, { "p", "c" },
    { "cn1", "cn2" }, { "cn3", "cn4" }, { "cf1", "cf2" }, { "cf3", "cf4" },
};

static void tri__camera_helper_set_point(TriCameraHelper* h, const char* id, float x, float y, float z) {
    TriCamera* cam = h->camera;
    TriVector3 p = tri_vec3_apply_matrix4(tri_vec3(x, y, z), &cam->projectionMatrixInverse);
    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(h->geometry, "position");
    for (int l = 0; l < 25; l++)
        for (int k = 0; k < 2; k++)
            if (strcmp(tri__camera_helper_lines[l][k], id) == 0) tri_buffer_attribute_set_xyz(pos, l * 2 + k, p.x, p.y, p.z);
}

void tri_camera_helper_update(TriCameraHelper* h) {
    if (!h || h->objectType != TRI_CAMERA_HELPER) return;
    const float w = 1, hh = 1, nearZ = -1, farZ = 1; /* WebGL coordinate system */
    tri__camera_helper_set_point(h, "c", 0, 0, nearZ);
    tri__camera_helper_set_point(h, "t", 0, 0, farZ);
    tri__camera_helper_set_point(h, "n1", -w, -hh, nearZ);
    tri__camera_helper_set_point(h, "n2", w, -hh, nearZ);
    tri__camera_helper_set_point(h, "n3", -w, hh, nearZ);
    tri__camera_helper_set_point(h, "n4", w, hh, nearZ);
    tri__camera_helper_set_point(h, "f1", -w, -hh, farZ);
    tri__camera_helper_set_point(h, "f2", w, -hh, farZ);
    tri__camera_helper_set_point(h, "f3", -w, hh, farZ);
    tri__camera_helper_set_point(h, "f4", w, hh, farZ);
    tri__camera_helper_set_point(h, "u1", w * 0.7f, hh * 1.1f, nearZ);
    tri__camera_helper_set_point(h, "u2", -w * 0.7f, hh * 1.1f, nearZ);
    tri__camera_helper_set_point(h, "u3", 0, hh * 2, nearZ);
    tri__camera_helper_set_point(h, "cf1", -w, 0, farZ);
    tri__camera_helper_set_point(h, "cf2", w, 0, farZ);
    tri__camera_helper_set_point(h, "cf3", 0, -hh, farZ);
    tri__camera_helper_set_point(h, "cf4", 0, hh, farZ);
    tri__camera_helper_set_point(h, "cn1", -w, 0, nearZ);
    tri__camera_helper_set_point(h, "cn2", w, 0, nearZ);
    tri__camera_helper_set_point(h, "cn3", 0, -hh, nearZ);
    tri__camera_helper_set_point(h, "cn4", 0, hh, nearZ);
    tri_buffer_geometry_get_attribute(h->geometry, "position")->needsUpdate = true;
}

/* CubeCamera(near, far, renderTarget). The six cameras use fov -90 ("negative fov is not an
   error" in three.js): it mirrors each face into the cube map convention. Their orientation is
   three.js's WebGL coordinate system (updateCoordinateSystem), set up front. */
TriCubeCamera* tri_cube_camera_new(float near, float far, TriRenderTarget* renderTarget) {
    TriCubeCamera* cc = (TriCubeCamera*)tri__object_new(sizeof(TriCubeCamera), TRI_CUBE_CAMERA, "CubeCamera");
    cc->renderTarget = renderTarget;
    static const float ups[6][3] = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 0 } };
    static const float looks[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    for (int i = 0; i < 6; i++) {
        TriPerspectiveCamera* c = tri_perspective_camera_new(-90, 1, near, far);
        c->up = tri_vec3(ups[i][0], ups[i][1], ups[i][2]);
        tri_object3d_look_at(c, looks[i][0], looks[i][1], looks[i][2]);
        tri_object3d_add(cc, c);
    }
    tri_object3d_update_matrix_world(cc, false);
    return cc;
}

TriCameraHelper* tri_camera_helper_new(void* camera) {
    TriObject3D* c = tri__as_object3d(camera, "tri_camera_helper_new");
    if (!c || !tri__is_camera(c)) {
        TRI_LOG_ERROR("tri_camera_helper_new: argument is not a camera");
        return NULL;
    }
    TriCameraHelper* h = (TriCameraHelper*)tri__object_new(sizeof(TriCameraHelper), TRI_CAMERA_HELPER, "CameraHelper");
    TriBufferGeometry* g = tri_buffer_geometry_new();
    tri_buffer_geometry_set_attribute(g, "position", tri_buffer_attribute_new(NULL, 50, 3));
    tri_buffer_geometry_set_attribute(g, "color", tri_buffer_attribute_new(NULL, 50, 3));
    TriLineBasicMaterial* m = tri_line_basic_material_new();
    m->vertexColors = true;
    m->toneMapped = false;
    h->geometry = g;
    h->material = (TriMaterial*)m;
    h->camera = (TriCamera*)c;
    tri_camera_update_projection_matrix(c);
    h->matrix = c->matrixWorld;
    h->matrixAutoUpdate = false;
    tri_camera_helper_update(h);
    /* setColors(frustum, cone, up, target, cross) */
    TriColor frustum = tri_color_hex(0xffaa00), cone = tri_color_hex(0xff0000), up = tri_color_hex(0x00aaff);
    TriColor target = tri_color_hex(0xffffff), cross = tri_color_hex(0x333333);
    TriBufferAttribute* col = tri_buffer_geometry_get_attribute(g, "color");
    for (int i = 0; i < 50; i++) {
        TriColor cc = i < 24 ? frustum : (i < 32 ? cone : (i < 38 ? up : (i < 40 ? target : cross)));
        tri_buffer_attribute_set_xyz(col, i, cc.r, cc.g, cc.b);
    }
    return h;
}

static bool tri__instance_index_ok(const TriInstancedMesh* m, int index, const char* func) {
    if (!m || m->_magic != TRI_MAGIC_OBJECT3D || m->objectType != TRI_INSTANCED_MESH) {
        TRI_LOG_ERROR("%s: argument is not an InstancedMesh", func);
        return false;
    }
    if (index < 0 || index >= m->instanceMatrix->count) {
        TRI_LOG_ERROR("%s: index %d out of range", func, index);
        return false;
    }
    return true;
}

void tri_instanced_mesh_set_matrix_at(TriInstancedMesh* m, int index, const TriMatrix4* matrix) {
    if (!tri__instance_index_ok(m, index, "tri_instanced_mesh_set_matrix_at")) return;
    memcpy((float*)m->instanceMatrix->array + index * 16, matrix->elements, sizeof(float) * 16);
}

TriMatrix4 tri_instanced_mesh_get_matrix_at(const TriInstancedMesh* m, int index) {
    TriMatrix4 r = tri_mat4_identity();
    if (!tri__instance_index_ok(m, index, "tri_instanced_mesh_get_matrix_at")) return r;
    memcpy(r.elements, (const float*)m->instanceMatrix->array + index * 16, sizeof(float) * 16);
    return r;
}

void tri_instanced_mesh_set_color_at(TriInstancedMesh* m, int index, TriColor color) {
    if (!tri__instance_index_ok(m, index, "tri_instanced_mesh_set_color_at")) return;
    if (!m->instanceColor) {
        /* three.js fills new instance colors with white */
        int n = m->instanceMatrix->count;
        m->instanceColor = tri_instanced_buffer_attribute_new(NULL, n, 3);
        float* c = (float*)m->instanceColor->array;
        for (int i = 0; i < n * 3; i++) c[i] = 1.0f;
    }
    float* c = (float*)m->instanceColor->array + index * 3;
    c[0] = color.r; c[1] = color.g; c[2] = color.b;
}

TriColor tri_instanced_mesh_get_color_at(const TriInstancedMesh* m, int index) {
    if (!tri__instance_index_ok(m, index, "tri_instanced_mesh_get_color_at") || !m->instanceColor) return tri_color_rgb(1, 1, 1);
    const float* c = (const float*)m->instanceColor->array + index * 3;
    return tri_color_rgb(c[0], c[1], c[2]);
}

TriPerspectiveCamera* tri_perspective_camera_new(float fov, float aspect, float near, float far) {
    TriPerspectiveCamera* c = (TriPerspectiveCamera*)tri__object_new(sizeof(TriPerspectiveCamera), TRI_PERSPECTIVE_CAMERA, "PerspectiveCamera");
    tri__camera_init((TriCamera*)c);
    c->fov = fov;
    c->aspect = aspect;
    c->near = near;
    c->far = far;
    c->zoom = 1;
    tri_camera_update_projection_matrix(c);
    return c;
}

TriOrthographicCamera* tri_orthographic_camera_new(float left, float right, float top, float bottom, float near, float far) {
    TriOrthographicCamera* c = (TriOrthographicCamera*)tri__object_new(sizeof(TriOrthographicCamera), TRI_ORTHOGRAPHIC_CAMERA, "OrthographicCamera");
    tri__camera_init((TriCamera*)c);
    c->left = left;
    c->right = right;
    c->top = top;
    c->bottom = bottom;
    c->near = near;
    c->far = far;
    c->zoom = 1;
    tri_camera_update_projection_matrix(c);
    return c;
}

void tri_camera_update_projection_matrix(void* camera) {
    TriObject3D* o = tri__as_object3d(camera, "tri_camera_update_projection_matrix");
    if (!o) return;
    if (o->objectType == TRI_PERSPECTIVE_CAMERA) {
        /* PerspectiveCamera.updateProjectionMatrix (no view offset / filmOffset yet) */
        TriPerspectiveCamera* c = (TriPerspectiveCamera*)o;
        float near = c->near;
        float top = near * tanf(tri_deg_to_rad(0.5f * c->fov)) / c->zoom;
        float height = 2 * top;
        float width = c->aspect * height;
        float left = -0.5f * width;
        c->projectionMatrix = tri_mat4_make_perspective(left, left + width, top, top - height, near, c->far);
        c->projectionMatrixInverse = tri_mat4_invert(&c->projectionMatrix);
    } else if (o->objectType == TRI_ORTHOGRAPHIC_CAMERA) {
        TriOrthographicCamera* c = (TriOrthographicCamera*)o;
        float dx = (c->right - c->left) / (2 * c->zoom);
        float dy = (c->top - c->bottom) / (2 * c->zoom);
        float cx = (c->right + c->left) / 2;
        float cy = (c->top + c->bottom) / 2;
        c->projectionMatrix = tri_mat4_make_orthographic(cx - dx, cx + dx, cy + dy, cy - dy, c->near, c->far);
        c->projectionMatrixInverse = tri_mat4_invert(&c->projectionMatrix);
    } else {
        TRI_LOG_ERROR("tri_camera_update_projection_matrix: object is not a camera");
    }
}

static void* tri__light_new(size_t size, TriObjectType objectType, const char* type, uint32_t hex, float intensity) {
    TriLight* l = (TriLight*)tri__object_new(size, objectType, type);
    l->color = tri_color_hex(hex);
    l->intensity = intensity;
    return l;
}

static TriLightShadow* tri__light_shadow_new(TriCamera* camera) {
    TriLightShadow* s = (TriLightShadow*)tri__alloc(sizeof(TriLightShadow));
    s->camera = camera;
    s->mapSize = tri_vec2(512, 512);
    s->bias = 0;
    s->normalBias = 0;
    s->radius = 1;
    s->intensity = 1;
    s->focus = 1;
    s->blurSamples = 8;
    s->lightSize = 0.02f;
    s->maxRadius = 24;
    s->autoUpdate = true;
    s->needsUpdate = false;
    s->matrix = tri_mat4_identity();
    return s;
}

TriAmbientLight* tri_ambient_light_new(uint32_t hex, float intensity) {
    return (TriAmbientLight*)tri__light_new(sizeof(TriAmbientLight), TRI_AMBIENT_LIGHT, "AmbientLight", hex, intensity);
}

TriDirectionalLight* tri_directional_light_new(uint32_t hex, float intensity) {
    TriDirectionalLight* l = (TriDirectionalLight*)tri__light_new(sizeof(TriDirectionalLight), TRI_DIRECTIONAL_LIGHT, "DirectionalLight", hex, intensity);
    l->position = tri_vec3(0, 1, 0); /* Object3D.DEFAULT_UP, as in three.js */
    l->target = tri_object3d_new();
    tri_object3d_update_matrix(l);
    /* DirectionalLightShadow: OrthographicCamera(-5, 5, 5, -5, 0.5, 500) */
    l->shadow = tri__light_shadow_new((TriCamera*)tri_orthographic_camera_new(-5, 5, 5, -5, 0.5f, 500));
    return l;
}

TriSpotLight* tri_spot_light_new(uint32_t hex, float intensity, float distance, float angle, float penumbra, float decay) {
    TriSpotLight* l = (TriSpotLight*)tri__light_new(sizeof(TriSpotLight), TRI_SPOT_LIGHT, "SpotLight", hex, intensity);
    l->position = tri_vec3(0, 1, 0); /* Object3D.DEFAULT_UP */
    l->target = tri_object3d_new();
    l->distance = distance;
    l->angle = angle;
    l->penumbra = penumbra;
    l->decay = decay;
    tri_object3d_update_matrix(l);
    /* SpotLightShadow: PerspectiveCamera(50, 1, 0.5, 500) */
    l->shadow = tri__light_shadow_new((TriCamera*)tri_perspective_camera_new(50, 1, 0.5f, 500));
    return l;
}

TriHemisphereLight* tri_hemisphere_light_new(uint32_t sky, uint32_t ground, float intensity) {
    TriHemisphereLight* l = (TriHemisphereLight*)tri__light_new(sizeof(TriHemisphereLight), TRI_HEMISPHERE_LIGHT, "HemisphereLight", sky, intensity);
    l->groundColor = tri_color_hex(ground);
    l->position = tri_vec3(0, 1, 0); /* Object3D.DEFAULT_UP */
    tri_object3d_update_matrix(l);
    return l;
}

/* LightProbeGridWebGL (three.js addons/lighting) */
TriLightProbeGrid* tri_light_probe_grid_new(float width, float height, float depth, int widthProbes, int heightProbes, int depthProbes) {
    TriLightProbeGrid* g = (TriLightProbeGrid*)tri__light_new(sizeof(TriLightProbeGrid), TRI_LIGHT_PROBE_GRID, "LightProbeGridWebGL", 0xffffff, 1);
    g->width = width;
    g->height = height;
    g->depth = depth;
    g->resolution = tri_vec3((float)(widthProbes > 0 ? widthProbes : (int)fmaxf(1, roundf(width))),
                             (float)(heightProbes > 0 ? heightProbes : (int)fmaxf(1, roundf(height))),
                             (float)(depthProbes > 0 ? depthProbes : (int)fmaxf(1, roundf(depth))));
    tri_light_probe_grid_update_bounding_box(g);
    return g;
}

TriVector3 tri_light_probe_grid_get_probe_position(const TriLightProbeGrid* g, int ix, int iy, int iz) {
    TriVector3 p = g->position, r = g->resolution;
    return tri_vec3(p.x - g->width / 2 + (ix + 0.5f) * g->width / r.x,
                    p.y - g->height / 2 + (iy + 0.5f) * g->height / r.y,
                    p.z - g->depth / 2 + (iz + 0.5f) * g->depth / r.z);
}

void tri_light_probe_grid_update_bounding_box(TriLightProbeGrid* g) {
    /* boundingBox.setFromCenterAndSize(position, (width, height, depth)) */
    TriVector3 h = tri_vec3(g->width / 2, g->height / 2, g->depth / 2);
    g->boundingBox.min = tri_vec3_sub(g->position, h);
    g->boundingBox.max = tri_vec3_add(g->position, h);
}

void tri_light_probe_grid_set_coefficients(TriLightProbeGrid* g, const float* sh) {
    int nx = (int)g->resolution.x, ny = (int)g->resolution.y, nz = (int)g->resolution.z;
    if (!sh || nx < 1 || ny < 1 || nz < 1) return;
    int padded = nz + 2;   /* ATLAS_PADDING = 1 at each end of every sub-volume */
    int slices = 7 * padded;
    size_t sliceTexels = (size_t)nx * (size_t)ny;
    uint16_t* atlas = (uint16_t*)tri__alloc(sliceTexels * (size_t)slices * 4 * sizeof(uint16_t));
    for (int iz = 0; iz < nz; iz++) {
        for (int iy = 0; iy < ny; iy++) {
            for (int ix = 0; ix < nx; ix++) {
                const float* c = sh + (((size_t)iz * ny + iy) * nx + ix) * 27;
                /* 27 floats packed into 7 RGBA texels: (c0.rgb c1.r) (c1.gb c2.rg) (c2.b c3.rgb)
                   (c4.rgb c5.r) (c5.gb c6.rg) (c6.b c7.rgb) (c8.rgb 0) */
                float packed[28];
                memcpy(packed, c, 12 * sizeof(float));             /* c0..c3 */
                memcpy(packed + 12, c + 12, 15 * sizeof(float));    /* c4..c8 */
                packed[27] = 0;
                for (int t = 0; t < 7; t++) {
                    int first = t * padded + 1 + iz;
                    for (int copy = 0; copy < 3; copy++) {
                        int slice = copy == 0 ? first : (copy == 1 ? (iz == 0 ? t * padded : -1) : (iz == nz - 1 ? t * padded + nz + 1 : -1));
                        if (slice < 0) continue;
                        uint16_t* texel = atlas + (((size_t)slice * ny + iy) * nx + ix) * 4;
                        for (int k = 0; k < 4; k++) texel[k] = tri__f32_to_f16(packed[t * 4 + k]);
                    }
                }
            }
        }
    }
    if (g->texture) tri_texture_dispose(g->texture);
    g->texture = tri_data3d_texture_new(atlas, nx, ny, slices, TRI_RGBA_FORMAT, TRI_HALF_FLOAT_TYPE);
    g->texture->minFilter = TRI_LINEAR_FILTER;
    g->texture->magFilter = TRI_LINEAR_FILTER;
    tri__free(atlas);
}

TriPointLight* tri_point_light_new(uint32_t hex, float intensity, float distance, float decay) {
    TriPointLight* l = (TriPointLight*)tri__light_new(sizeof(TriPointLight), TRI_POINT_LIGHT, "PointLight", hex, intensity);
    l->distance = distance;
    l->decay = decay;
    return l;
}

void tri_object3d_free(void* object) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_free");
    if (!o) return;
    if (o->parent) tri_object3d_remove(o->parent, o);
    while (o->childrenCount > 0) {
        TriObject3D* child = o->children[o->childrenCount - 1];
        tri_object3d_free(child); /* removes itself from o->children */
    }
    if (o->objectType == TRI_DIRECTIONAL_LIGHT || o->objectType == TRI_SPOT_LIGHT) {
        TriObject3D* target = o->objectType == TRI_SPOT_LIGHT ? ((TriSpotLight*)o)->target : ((TriDirectionalLight*)o)->target;
        if (target && !target->parent) tri_object3d_free(target);
    }
    if (tri__is_light(o) && ((TriLight*)o)->shadow) {
        TriLightShadow* s = ((TriLight*)o)->shadow;
        if (s->camera) tri_object3d_free(s->camera);
        if (s->map) tri_render_target_dispose(s->map);
        if (s->mapPass) tri_render_target_dispose(s->mapPass);
        if (s->_mapDepth) tri_render_target_dispose(s->_mapDepth);
        tri__free(s);
    }
    if (o->objectType == TRI_LIGHT_PROBE_GRID && ((TriLightProbeGrid*)o)->texture)
        tri_texture_dispose(((TriLightProbeGrid*)o)->texture);
    if (o->objectType == TRI_CAMERA_HELPER || o->objectType == TRI_SKELETON_HELPER) {
        TriMesh* h = (TriMesh*)o;
        tri_buffer_geometry_dispose(h->geometry);
        tri_material_dispose(h->material);
        if (o->objectType == TRI_SKELETON_HELPER) tri__free(((TriSkeletonHelper*)o)->bones);
    }
    if (o->objectType == TRI_INSTANCED_MESH) {
        TriInstancedMesh* m = (TriInstancedMesh*)o;
        tri_buffer_attribute_free(m->instanceMatrix);
        if (m->instanceColor) tri_buffer_attribute_free(m->instanceColor);
    }
    tri__free(o->children);
    o->_magic = 0;
    tri__free(o);
}

/* -------------------------------------------------------------------------- */
/* Hierarchy                                                                   */
/* -------------------------------------------------------------------------- */

void tri_object3d_add(void* parent, void* child) {
    TriObject3D* p = tri__as_object3d(parent, "tri_object3d_add");
    TriObject3D* c = tri__as_object3d(child, "tri_object3d_add");
    if (!p || !c) return;
    if (p == c) {
        TRI_LOG_ERROR("tri_object3d_add: an object can't be added as a child of itself");
        return;
    }
    if (c->parent) tri_object3d_remove(c->parent, c);
    if (p->childrenCount == p->_childrenCapacity) {
        int cap = p->_childrenCapacity ? p->_childrenCapacity * 2 : 4;
        TriObject3D** children = (TriObject3D**)realloc(p->children, sizeof(TriObject3D*) * (size_t)cap);
        if (!children) { TRI_LOG_ERROR("out of memory"); abort(); }
        p->children = children;
        p->_childrenCapacity = cap;
    }
    p->children[p->childrenCount++] = c;
    c->parent = p;
}

void tri_object3d_remove(void* parent, void* child) {
    TriObject3D* p = tri__as_object3d(parent, "tri_object3d_remove");
    TriObject3D* c = tri__as_object3d(child, "tri_object3d_remove");
    if (!p || !c) return;
    for (int i = 0; i < p->childrenCount; i++) {
        if (p->children[i] == c) {
            memmove(&p->children[i], &p->children[i + 1], sizeof(TriObject3D*) * (size_t)(p->childrenCount - i - 1));
            p->childrenCount--;
            c->parent = NULL;
            return;
        }
    }
}

void tri_object3d_set_name(void* object, const char* name) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_set_name");
    if (!o) return;
    snprintf(o->name, sizeof(o->name), "%s", name ? name : "");
}

void* tri_object3d_get_object_by_name(void* object, const char* name) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_get_object_by_name");
    if (!o || !name) return NULL;
    if (strcmp(o->name, name) == 0) return o;
    for (int i = 0; i < o->childrenCount; i++) {
        void* found = tri_object3d_get_object_by_name(o->children[i], name);
        if (found) return found;
    }
    return NULL;
}

void tri_object3d_traverse(void* object, void (*callback)(TriObject3D*, void*), void* user) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_traverse");
    if (!o) return;
    callback(o, user);
    for (int i = 0; i < o->childrenCount; i++) tri_object3d_traverse(o->children[i], callback, user);
}

/* -------------------------------------------------------------------------- */
/* Transforms                                                                  */
/* -------------------------------------------------------------------------- */

static bool tri__euler_eq(TriEuler a, TriEuler b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.order == b.order;
}

static bool tri__quat_eq(TriQuaternion a, TriQuaternion b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

void tri__sync_rotation(TriObject3D* o) {
    bool rotChanged = !tri__euler_eq(o->rotation, o->_syncedRotation);
    bool quatChanged = !tri__quat_eq(o->quaternion, o->_syncedQuaternion);
    if (rotChanged) {
        /* If both changed, rotation wins (it's what ported demos poke at most). */
        o->quaternion = tri_quat_set_from_euler(o->rotation);
    } else if (quatChanged) {
        o->rotation = tri_euler_set_from_quaternion(o->quaternion, o->rotation.order);
    }
    o->_syncedRotation = o->rotation;
    o->_syncedQuaternion = o->quaternion;
}

void tri_object3d_update_matrix(void* object) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_update_matrix");
    if (!o) return;
    tri__sync_rotation(o);
    o->matrix = tri_mat4_compose(o->position, o->quaternion, o->scale);
    o->matrixWorldNeedsUpdate = true;
}

static void tri__after_world_update(TriObject3D* o) {
    if (tri__is_camera(o)) {
        TriCamera* c = (TriCamera*)o;
        c->matrixWorldInverse = tri_mat4_invert(&c->matrixWorld);
    } else if (o->objectType == TRI_SKINNED_MESH) {
        TriSkinnedMesh* m = (TriSkinnedMesh*)o;
        m->bindMatrixInverse = m->bindMode == TRI_ATTACHED_BIND_MODE ? tri_mat4_invert(&m->matrixWorld)
                                                                     : tri_mat4_invert(&m->bindMatrix);
    }
}

void tri_object3d_update_matrix_world(void* object, bool force) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_update_matrix_world");
    if (!o) return;
    if (o->objectType == TRI_CAMERA_HELPER) {
        /* three.js: helper.matrix = camera.matrixWorld (the same object) */
        o->matrix = ((TriCameraHelper*)o)->camera->matrixWorld;
        o->matrixWorldNeedsUpdate = true;
    }
    if (o->objectType == TRI_SKELETON_HELPER) tri__skeleton_helper_update((TriSkeletonHelper*)o);
    if (o->matrixAutoUpdate) tri_object3d_update_matrix(o);
    if (o->matrixWorldNeedsUpdate || force) {
        if (o->matrixWorldAutoUpdate) {
            if (o->parent) o->matrixWorld = tri_mat4_multiply(&o->parent->matrixWorld, &o->matrix);
            else o->matrixWorld = o->matrix;
            tri__after_world_update(o);
        }
        o->matrixWorldNeedsUpdate = false;
        force = true;
    }
    for (int i = 0; i < o->childrenCount; i++) tri_object3d_update_matrix_world(o->children[i], force);
}

void tri_object3d_update_world_matrix(void* object, bool updateParents, bool updateChildren) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_update_world_matrix");
    if (!o) return;
    if (updateParents && o->parent) tri_object3d_update_world_matrix(o->parent, true, false);
    if (o->matrixAutoUpdate) tri_object3d_update_matrix(o);
    if (o->matrixWorldAutoUpdate) {
        if (o->parent) o->matrixWorld = tri_mat4_multiply(&o->parent->matrixWorld, &o->matrix);
        else o->matrixWorld = o->matrix;
        tri__after_world_update(o);
    }
    if (updateChildren) {
        for (int i = 0; i < o->childrenCount; i++) tri_object3d_update_world_matrix(o->children[i], false, true);
    }
}

void tri_object3d_look_at(void* object, float x, float y, float z) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_look_at");
    if (!o) return;
    TriVector3 target = tri_vec3(x, y, z);
    tri_object3d_update_world_matrix(o, true, false);
    TriVector3 position = tri_vec3_set_from_matrix_position(&o->matrixWorld);
    TriMatrix4 m;
    if (tri__is_camera(o) || tri__is_light(o)) m = tri_mat4_look_at(position, target, o->up);
    else m = tri_mat4_look_at(target, position, o->up);
    TriQuaternion q = tri_quat_set_from_rotation_matrix(&m);
    if (o->parent) {
        TriMatrix4 pm = o->parent->matrixWorld;
        TriQuaternion pq;
        tri_mat4_decompose(&pm, NULL, &pq, NULL);
        q = tri_quat_multiply(tri_quat_invert(pq), q);
    }
    o->quaternion = q;
    o->rotation = tri_euler_set_from_quaternion(q, o->rotation.order);
    o->_syncedRotation = o->rotation;
    o->_syncedQuaternion = o->quaternion;
}

void tri_object3d_rotate_on_axis(void* object, TriVector3 axis, float angle) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_rotate_on_axis");
    if (!o) return;
    tri__sync_rotation(o);
    o->quaternion = tri_quat_multiply(o->quaternion, tri_quat_set_from_axis_angle(axis, angle));
    o->rotation = tri_euler_set_from_quaternion(o->quaternion, o->rotation.order);
    o->_syncedRotation = o->rotation;
    o->_syncedQuaternion = o->quaternion;
}

void tri_object3d_rotate_x(void* object, float angle) { tri_object3d_rotate_on_axis(object, tri_vec3(1, 0, 0), angle); }
void tri_object3d_rotate_y(void* object, float angle) { tri_object3d_rotate_on_axis(object, tri_vec3(0, 1, 0), angle); }
void tri_object3d_rotate_z(void* object, float angle) { tri_object3d_rotate_on_axis(object, tri_vec3(0, 0, 1), angle); }

void tri_object3d_translate_on_axis(void* object, TriVector3 axis, float distance) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_translate_on_axis");
    if (!o) return;
    tri__sync_rotation(o);
    TriVector3 v = tri_vec3_apply_quaternion(axis, o->quaternion);
    o->position = tri_vec3_add(o->position, tri_vec3_multiply_scalar(v, distance));
}

void tri_object3d_apply_matrix4(void* object, const TriMatrix4* m) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_apply_matrix4");
    if (!o) return;
    if (o->matrixAutoUpdate) tri_object3d_update_matrix(o);
    TriMatrix4 mm = tri_mat4_multiply(m, &o->matrix);
    o->matrix = mm;
    tri_mat4_decompose(&mm, &o->position, &o->quaternion, &o->scale);
    o->rotation = tri_euler_set_from_quaternion(o->quaternion, o->rotation.order);
    o->_syncedRotation = o->rotation;
    o->_syncedQuaternion = o->quaternion;
}

TriVector3 tri_object3d_get_world_position(void* object) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_get_world_position");
    if (!o) return tri_vec3(0, 0, 0);
    tri_object3d_update_world_matrix(o, true, false);
    return tri_vec3_set_from_matrix_position(&o->matrixWorld);
}

TriVector3 tri_object3d_get_world_direction(void* object) {
    TriObject3D* o = tri__as_object3d(object, "tri_object3d_get_world_direction");
    if (!o) return tri_vec3(0, 0, 1);
    tri_object3d_update_world_matrix(o, true, false);
    const float* e = o->matrixWorld.elements;
    TriVector3 d = tri_vec3_normalize(tri_vec3(e[8], e[9], e[10]));
    /* cameras look down their local -Z axis */
    return tri__is_camera(o) ? tri_vec3_negate(d) : d;
}

/* -------------------------------------------------------------------------- */
/* Timer (three.js src/core/Timer.js)                                          */
/* -------------------------------------------------------------------------- */

TriTimer tri_timer(void) {
    TriTimer t;
    memset(&t, 0, sizeof(t));
    t.timescale = 1;
    return t;
}

void tri_timer_update(TriTimer* t, double timestamp) {
    t->previousTime = t->currentTime;
    t->currentTime = timestamp - t->startTime;
    t->delta = (t->currentTime - t->previousTime) * t->timescale;
    t->elapsed += t->delta;
}

float tri_timer_get_delta(const TriTimer* t) { return (float)(t->delta / 1000.0); }
float tri_timer_get_elapsed(const TriTimer* t) { return (float)(t->elapsed / 1000.0); }
