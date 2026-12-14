/*
    trident.h -- a C library that mirrors the three.js API.

    The goal is that a three.js demo can be ported line by line:

        three.js                                   trident
        ---------------------------------------    ---------------------------------------------
        const scene = new THREE.Scene();           TriScene* scene = tri_scene_new();
        new THREE.PerspectiveCamera(75, a, .1, 1e3) tri_perspective_camera_new(75, a, 0.1f, 1000);
        new THREE.BoxGeometry(1, 1, 1)             tri_box_geometry_new(1, 1, 1, 1, 1, 1);
        new THREE.MeshBasicMaterial({color: c})    m = tri_mesh_basic_material_new(); m->color = tri_color_hex(c);
        new THREE.Mesh(geometry, material)         tri_mesh_new(geometry, material);
        scene.add(cube)                            tri_object3d_add(scene, cube);
        cube.rotation.x += 0.01                    cube->rotation.x += 0.01f;
        camera.position.z = 5                      camera->position.z = 5;
        renderer.render(scene, camera)             tri_renderer_render(renderer, scene, camera);
        renderer.setAnimationLoop(animate)         tri_renderer_set_animation_loop(renderer, animate, NULL);

    Conventions
    -----------
    - Types are `TriPascalCase`, functions are `tri_snake_case`, struct fields keep
      the exact three.js names (camelCase) so ported code reads the same.
    - Every scene-graph type (TriScene, TriMesh, TriPerspectiveCamera, ...) starts
      with the same TriObject3D fields, so any of them can be passed where a
      `void* object` is taken, and its fields (position, rotation, ...) are
      directly accessible: `mesh->position.x = 1;`
    - Math types are small value types. Functions return new values instead of
      mutating: `v.add(b)` becomes `v = tri_vec3_add(v, b)`.
    - Colors given as hex (0xRRGGBB) are sRGB, and are stored linear, exactly
      like three.js with ColorManagement enabled (the default).
    - Units are the same as three.js: radians for rotations, degrees for
      PerspectiveCamera.fov, milliseconds for the animation loop time.
    - Memory: objects are heap allocated by *_new and released by *_free /
      *_dispose. Freeing an object does not free its geometry or material
      (same as three.js, where geometry.dispose() is explicit).

    Rotation vs quaternion: three.js keeps `rotation` and `quaternion` in sync
    with change callbacks. trident syncs lazily: whichever of the two you
    changed most recently wins when the matrix is next updated.

    License: MIT. See LICENSE.
*/
#ifndef TRIDENT_H
#define TRIDENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TRI_VERSION "0.1.0"

/* ========================================================================== */
/*  Math                                                                       */
/* ========================================================================== */

#define TRI_PI 3.14159265358979323846f

typedef struct TriVector2 { float x, y; } TriVector2;
typedef struct TriVector3 { float x, y, z; } TriVector3;
typedef struct TriVector4 { float x, y, z, w; } TriVector4;
typedef struct TriQuaternion { float x, y, z, w; } TriQuaternion;

typedef enum TriEulerOrder {
    TRI_EULER_XYZ = 0, /* three.js default */
    TRI_EULER_YXZ,
    TRI_EULER_ZXY,
    TRI_EULER_ZYX,
    TRI_EULER_YZX,
    TRI_EULER_XZY,
} TriEulerOrder;

typedef struct TriEuler { float x, y, z; TriEulerOrder order; } TriEuler;

/* Column-major, exactly like three.js Matrix4.elements. */
typedef struct TriMatrix4 { float elements[16]; } TriMatrix4;
typedef struct TriMatrix3 { float elements[9]; } TriMatrix3;

/* Linear-space RGB. */
typedef struct TriColor { float r, g, b; } TriColor;

static inline TriVector2 tri_vec2(float x, float y) { TriVector2 v = { x, y }; return v; }
static inline TriVector3 tri_vec3(float x, float y, float z) { TriVector3 v = { x, y, z }; return v; }
static inline TriVector4 tri_vec4(float x, float y, float z, float w) { TriVector4 v = { x, y, z, w }; return v; }

float tri_deg_to_rad(float degrees); /* MathUtils.degToRad */
float tri_rad_to_deg(float radians); /* MathUtils.radToDeg */
float tri_clamp(float value, float min, float max);
float tri_lerp(float x, float y, float t);

/* Vector3 */
TriVector3 tri_vec3_add(TriVector3 a, TriVector3 b);
TriVector3 tri_vec3_sub(TriVector3 a, TriVector3 b);
TriVector3 tri_vec3_multiply(TriVector3 a, TriVector3 b);
TriVector3 tri_vec3_multiply_scalar(TriVector3 v, float s);
TriVector3 tri_vec3_negate(TriVector3 v);
float      tri_vec3_dot(TriVector3 a, TriVector3 b);
TriVector3 tri_vec3_cross(TriVector3 a, TriVector3 b);
float      tri_vec3_length(TriVector3 v);
float      tri_vec3_length_sq(TriVector3 v);
float      tri_vec3_distance_to(TriVector3 a, TriVector3 b);
TriVector3 tri_vec3_normalize(TriVector3 v);
TriVector3 tri_vec3_lerp(TriVector3 a, TriVector3 b, float t);
TriVector3 tri_vec3_apply_matrix4(TriVector3 v, const TriMatrix4* m);    /* with perspective divide */
TriVector3 tri_vec3_apply_quaternion(TriVector3 v, TriQuaternion q);
TriVector3 tri_vec3_transform_direction(TriVector3 v, const TriMatrix4* m); /* normalized */
TriVector3 tri_vec3_set_from_matrix_position(const TriMatrix4* m);
TriVector3 tri_vec3_set_from_spherical_coords(float radius, float phi, float theta);

/* Quaternion */
TriQuaternion tri_quat_identity(void);
TriQuaternion tri_quat_set_from_euler(TriEuler e);
TriQuaternion tri_quat_set_from_axis_angle(TriVector3 axis, float angle);
TriQuaternion tri_quat_set_from_rotation_matrix(const TriMatrix4* m);
TriQuaternion tri_quat_multiply(TriQuaternion a, TriQuaternion b);
TriQuaternion tri_quat_normalize(TriQuaternion q);
TriQuaternion tri_quat_invert(TriQuaternion q);
TriQuaternion tri_quat_slerp(TriQuaternion a, TriQuaternion b, float t);
float         tri_quat_dot(TriQuaternion a, TriQuaternion b);

/* Euler */
TriEuler tri_euler(float x, float y, float z, TriEulerOrder order);
TriEuler tri_euler_set_from_rotation_matrix(const TriMatrix4* m, TriEulerOrder order);
TriEuler tri_euler_set_from_quaternion(TriQuaternion q, TriEulerOrder order);

/* Matrix4 */
TriMatrix4 tri_mat4_identity(void);
TriMatrix4 tri_mat4_set(float n11, float n12, float n13, float n14,
                        float n21, float n22, float n23, float n24,
                        float n31, float n32, float n33, float n34,
                        float n41, float n42, float n43, float n44); /* row-major args, like three.js */
TriMatrix4 tri_mat4_multiply(const TriMatrix4* a, const TriMatrix4* b); /* a * b */
TriMatrix4 tri_mat4_invert(const TriMatrix4* m);
TriMatrix4 tri_mat4_transpose(const TriMatrix4* m);
float      tri_mat4_determinant(const TriMatrix4* m);
TriMatrix4 tri_mat4_compose(TriVector3 position, TriQuaternion quaternion, TriVector3 scale);
void       tri_mat4_decompose(const TriMatrix4* m, TriVector3* position, TriQuaternion* quaternion, TriVector3* scale);
TriMatrix4 tri_mat4_make_rotation_from_quaternion(TriQuaternion q);
TriMatrix4 tri_mat4_make_translation(float x, float y, float z);
TriMatrix4 tri_mat4_make_scale(float x, float y, float z);
TriMatrix4 tri_mat4_make_rotation_x(float theta);
TriMatrix4 tri_mat4_make_rotation_y(float theta);
TriMatrix4 tri_mat4_make_rotation_z(float theta);
TriMatrix4 tri_mat4_make_rotation_axis(TriVector3 axis, float angle);
/* Rotation-only lookAt, like Matrix4.lookAt(eye, target, up). */
TriMatrix4 tri_mat4_look_at(TriVector3 eye, TriVector3 target, TriVector3 up);
TriMatrix4 tri_mat4_make_perspective(float left, float right, float top, float bottom, float near, float far);
TriMatrix4 tri_mat4_make_orthographic(float left, float right, float top, float bottom, float near, float far);

/* Matrix3 */
TriMatrix3 tri_mat3_get_normal_matrix(const TriMatrix4* m); /* inverse transpose of upper 3x3 */

/* Color. Hex inputs are sRGB and get converted to linear, like three.js. */
TriColor tri_color_hex(uint32_t hex);                   /* new Color(0xff0000) */
TriColor tri_color_rgb(float r, float g, float b);      /* new Color(r, g, b): linear, no conversion */
TriColor tri_color_hsl(float h, float s, float l);      /* Color.setHSL (no conversion, like three.js) */
uint32_t tri_color_get_hex(TriColor c);                 /* back to sRGB hex */
TriColor tri_color_multiply_scalar(TriColor c, float s);
TriColor tri_color_lerp(TriColor a, TriColor b, float t);
float    tri_srgb_to_linear(float c);
float    tri_linear_to_srgb(float c);

/* ========================================================================== */
/*  Core: BufferAttribute and BufferGeometry                                   */
/* ========================================================================== */

typedef enum TriArrayType {
    TRI_FLOAT32 = 0,
    TRI_UINT16,
    TRI_UINT32,
} TriArrayType;

typedef struct TriBufferAttribute {
    void*        array;      /* owned copy of the data */
    TriArrayType arrayType;
    int          itemSize;
    int          count;      /* number of items (array length / itemSize) */
    bool         normalized;
    /* Set to true after changing array contents (three.js: needsUpdate = true). */
    bool         needsUpdate;
    int          version;
    /* internal */
    uint32_t     _gpuBuffer;
    int          _gpuVersion;
    size_t       _gpuSize;
} TriBufferAttribute;

/* new THREE.BufferAttribute(new Float32Array(data), itemSize). Data is copied. */
TriBufferAttribute* tri_buffer_attribute_new(const float* data, int count, int itemSize);
/* Index attribute (three.js: geometry.setIndex([...])). Data is copied. */
TriBufferAttribute* tri_index_attribute_new(const uint32_t* data, int count);
void   tri_buffer_attribute_free(TriBufferAttribute* attr);
float  tri_buffer_attribute_get_x(const TriBufferAttribute* attr, int index);
float  tri_buffer_attribute_get_y(const TriBufferAttribute* attr, int index);
float  tri_buffer_attribute_get_z(const TriBufferAttribute* attr, int index);
void   tri_buffer_attribute_set_xyz(TriBufferAttribute* attr, int index, float x, float y, float z);

#define TRI_MAX_GEOMETRY_ATTRIBUTES 8
#define TRI_MAX_GEOMETRY_GROUPS 16

typedef struct TriGeometryGroup { int start, count, materialIndex; } TriGeometryGroup;

typedef struct TriBufferGeometry {
    uint32_t            _magic;
    uint32_t            id;
    const char*         type; /* "BufferGeometry", "BoxGeometry", ... */
    TriBufferAttribute* index;
    struct {
        char                name[32];
        TriBufferAttribute* attribute;
    } attributes[TRI_MAX_GEOMETRY_ATTRIBUTES];
    int                 attributeCount;
    TriGeometryGroup    groups[TRI_MAX_GEOMETRY_GROUPS];
    int                 groupCount;
    struct { int start, count; } drawRange; /* count < 0 means "everything" */
} TriBufferGeometry;

TriBufferGeometry*  tri_buffer_geometry_new(void);
/* Takes ownership of `attribute`; replaces an attribute of the same name. */
void                tri_buffer_geometry_set_attribute(TriBufferGeometry* g, const char* name, TriBufferAttribute* attribute);
TriBufferAttribute* tri_buffer_geometry_get_attribute(const TriBufferGeometry* g, const char* name);
/* Takes ownership of `index`. */
void                tri_buffer_geometry_set_index(TriBufferGeometry* g, TriBufferAttribute* index);
void                tri_buffer_geometry_add_group(TriBufferGeometry* g, int start, int count, int materialIndex);
void                tri_buffer_geometry_compute_vertex_normals(TriBufferGeometry* g);
/* Frees CPU data and GPU buffers (three.js: geometry.dispose()). */
void                tri_buffer_geometry_dispose(TriBufferGeometry* g);

/* Built-in geometries. Same parameters, order and defaults as three.js. */
TriBufferGeometry* tri_box_geometry_new(float width, float height, float depth,
                                        int widthSegments, int heightSegments, int depthSegments);
TriBufferGeometry* tri_plane_geometry_new(float width, float height, int widthSegments, int heightSegments);
TriBufferGeometry* tri_sphere_geometry_new(float radius, int widthSegments, int heightSegments,
                                           float phiStart, float phiLength, float thetaStart, float thetaLength);

/* ========================================================================== */
/*  Materials                                                                  */
/* ========================================================================== */

typedef enum TriMaterialType {
    TRI_MESH_BASIC_MATERIAL = 1,
    TRI_MESH_LAMBERT_MATERIAL,
    TRI_MESH_PHONG_MATERIAL,
    TRI_MESH_NORMAL_MATERIAL,
} TriMaterialType;

typedef enum TriSide {
    TRI_FRONT_SIDE = 0,
    TRI_BACK_SIDE = 1,
    TRI_DOUBLE_SIDE = 2,
} TriSide;

#define TRI_MATERIAL_FIELDS     \
    uint32_t        _magic;     \
    TriMaterialType materialType; \
    uint32_t        id;         \
    const char*     type;       \
    TriSide         side;       \
    bool            transparent;\
    float           opacity;    \
    bool            depthTest;  \
    bool            depthWrite; \
    bool            visible;    \
    bool            needsUpdate

typedef struct TriMaterial { TRI_MATERIAL_FIELDS; } TriMaterial;

typedef struct TriMeshBasicMaterial {
    TRI_MATERIAL_FIELDS;
    TriColor color;           /* default white */
} TriMeshBasicMaterial;

typedef struct TriMeshLambertMaterial {
    TRI_MATERIAL_FIELDS;
    TriColor color;           /* default white */
    TriColor emissive;        /* default black */
    float    emissiveIntensity;
} TriMeshLambertMaterial;

typedef struct TriMeshPhongMaterial {
    TRI_MATERIAL_FIELDS;
    TriColor color;           /* default white */
    TriColor emissive;        /* default black */
    float    emissiveIntensity;
    TriColor specular;        /* default 0x111111 */
    float    shininess;       /* default 30 */
} TriMeshPhongMaterial;

typedef struct TriMeshNormalMaterial {
    TRI_MATERIAL_FIELDS;
    bool flatShading;
} TriMeshNormalMaterial;

TriMeshBasicMaterial*   tri_mesh_basic_material_new(void);
TriMeshLambertMaterial* tri_mesh_lambert_material_new(void);
TriMeshPhongMaterial*   tri_mesh_phong_material_new(void);
TriMeshNormalMaterial*  tri_mesh_normal_material_new(void);
/* Works on any material (three.js: material.dispose()). */
void                    tri_material_dispose(void* material);

/* ========================================================================== */
/*  Scene graph                                                                */
/* ========================================================================== */

typedef enum TriObjectType {
    TRI_OBJECT3D = 1,
    TRI_GROUP,
    TRI_SCENE,
    TRI_MESH,
    TRI_PERSPECTIVE_CAMERA,
    TRI_ORTHOGRAPHIC_CAMERA,
    TRI_AMBIENT_LIGHT,
    TRI_DIRECTIONAL_LIGHT,
    TRI_POINT_LIGHT,
} TriObjectType;

struct TriObject3D;

#define TRI_OBJECT3D_FIELDS                     \
    uint32_t             _magic;                \
    TriObjectType        objectType;            \
    uint32_t             id;                    \
    const char*          type;                  \
    char                 name[64];              \
    struct TriObject3D*  parent;                \
    struct TriObject3D** children;              \
    int                  childrenCount;         \
    int                  _childrenCapacity;     \
    TriVector3           up;                    \
    TriVector3           position;              \
    TriEuler             rotation;              \
    TriQuaternion        quaternion;            \
    TriVector3           scale;                 \
    TriMatrix4           matrix;                \
    TriMatrix4           matrixWorld;           \
    bool                 matrixAutoUpdate;      \
    bool                 matrixWorldAutoUpdate; \
    bool                 matrixWorldNeedsUpdate;\
    bool                 visible;               \
    bool                 castShadow;            \
    bool                 receiveShadow;         \
    bool                 frustumCulled;         \
    int                  renderOrder;           \
    void*                userData;              \
    TriEuler             _syncedRotation;       \
    TriQuaternion        _syncedQuaternion

typedef struct TriObject3D { TRI_OBJECT3D_FIELDS; } TriObject3D;

typedef struct TriGroup { TRI_OBJECT3D_FIELDS; } TriGroup;

typedef struct TriScene {
    TRI_OBJECT3D_FIELDS;
    /* three.js: scene.background = new Color(...). Only used when hasBackground. */
    TriColor background;
    bool     hasBackground;
} TriScene;

typedef struct TriMesh {
    TRI_OBJECT3D_FIELDS;
    TriBufferGeometry* geometry;
    TriMaterial*       material;
} TriMesh;

#define TRI_CAMERA_FIELDS                 \
    TRI_OBJECT3D_FIELDS;                  \
    TriMatrix4 matrixWorldInverse;        \
    TriMatrix4 projectionMatrix;          \
    TriMatrix4 projectionMatrixInverse

typedef struct TriCamera { TRI_CAMERA_FIELDS; } TriCamera;

typedef struct TriPerspectiveCamera {
    TRI_CAMERA_FIELDS;
    float fov;    /* vertical, degrees */
    float aspect;
    float near;
    float far;
    float zoom;
} TriPerspectiveCamera;

typedef struct TriOrthographicCamera {
    TRI_CAMERA_FIELDS;
    float left, right, top, bottom;
    float near, far;
    float zoom;
} TriOrthographicCamera;

#define TRI_LIGHT_FIELDS     \
    TRI_OBJECT3D_FIELDS;     \
    TriColor color;          \
    float    intensity

typedef struct TriLight { TRI_LIGHT_FIELDS; } TriLight;

typedef struct TriAmbientLight { TRI_LIGHT_FIELDS; } TriAmbientLight;

typedef struct TriDirectionalLight {
    TRI_LIGHT_FIELDS;
    /* The light shines from `position` towards `target`'s world position.
       The target is owned by the light and starts at the origin. */
    TriObject3D* target;
} TriDirectionalLight;

typedef struct TriPointLight {
    TRI_LIGHT_FIELDS;
    float distance; /* 0 = infinite */
    float decay;    /* default 2 */
} TriPointLight;

/* Constructors. `object` arguments below accept any of these types. */
TriObject3D*           tri_object3d_new(void);
TriGroup*              tri_group_new(void);
TriScene*              tri_scene_new(void);
TriMesh*               tri_mesh_new(TriBufferGeometry* geometry, void* material);
TriPerspectiveCamera*  tri_perspective_camera_new(float fov, float aspect, float near, float far);
TriOrthographicCamera* tri_orthographic_camera_new(float left, float right, float top, float bottom, float near, float far);
TriAmbientLight*       tri_ambient_light_new(uint32_t hexColor, float intensity);
TriDirectionalLight*   tri_directional_light_new(uint32_t hexColor, float intensity);
TriPointLight*         tri_point_light_new(uint32_t hexColor, float intensity, float distance, float decay);

/* Frees the object (and, recursively, its children). Geometry and materials are not freed. */
void tri_object3d_free(void* object);

/* Object3D methods. */
void tri_object3d_add(void* parent, void* child);
void tri_object3d_remove(void* parent, void* child);
void tri_object3d_set_name(void* object, const char* name);
void* tri_object3d_get_object_by_name(void* object, const char* name);
void tri_object3d_update_matrix(void* object);
void tri_object3d_update_matrix_world(void* object, bool force);
void tri_object3d_update_world_matrix(void* object, bool updateParents, bool updateChildren);
void tri_object3d_look_at(void* object, float x, float y, float z);
void tri_object3d_rotate_on_axis(void* object, TriVector3 axis, float angle);
void tri_object3d_rotate_x(void* object, float angle);
void tri_object3d_rotate_y(void* object, float angle);
void tri_object3d_rotate_z(void* object, float angle);
void tri_object3d_translate_on_axis(void* object, TriVector3 axis, float distance);
TriVector3 tri_object3d_get_world_position(void* object);
TriVector3 tri_object3d_get_world_direction(void* object);
/* Visit `object` and all descendants depth-first (three.js: object.traverse(cb)). */
void tri_object3d_traverse(void* object, void (*callback)(TriObject3D* object, void* user), void* user);
/* Returns true if `object` is a valid trident Object3D (or subtype). */
bool tri_is_object3d(const void* object);

/* Camera methods. */
void tri_camera_update_projection_matrix(void* camera);

/* ========================================================================== */
/*  Renderer and window                                                        */
/* ========================================================================== */

typedef struct TriRenderer TriRenderer;

typedef struct TriRendererParameters {
    bool antialias;  /* default false, like three.js */
    bool alpha;      /* reserved */
} TriRendererParameters;

/* Animation loop callback. `time` is in milliseconds, like requestAnimationFrame. */
typedef void (*TriAnimationCallback)(double time, void* user);
typedef void (*TriEventCallback)(void* user);

/* new THREE.WebGLRenderer(params). params may be NULL. Only one renderer is supported. */
TriRenderer* tri_renderer_new(const TriRendererParameters* params);
/* Window size in logical pixels. Before the loop starts this sets the initial window
   size on desktop. On the web the canvas always fills the page. */
void  tri_renderer_set_size(TriRenderer* renderer, int width, int height);
void  tri_renderer_get_size(TriRenderer* renderer, int* width, int* height);
void  tri_renderer_set_pixel_ratio(TriRenderer* renderer, float ratio);
float tri_renderer_get_pixel_ratio(TriRenderer* renderer);
void  tri_renderer_set_clear_color(TriRenderer* renderer, uint32_t hexColor, float alpha);
void  tri_renderer_set_title(TriRenderer* renderer, const char* title); /* window title (desktop) */
void  tri_renderer_render(TriRenderer* renderer, void* scene, void* camera);
/* Starts the main loop. On desktop this blocks until the window is closed. On the web it
   returns immediately and the loop keeps running, so do not put code after it. Passing NULL
   is allowed but does not stop the loop. */
void  tri_renderer_set_animation_loop(TriRenderer* renderer, TriAnimationCallback callback, void* user);
void  tri_renderer_dispose(TriRenderer* renderer);

/* Stats for tests and debugging. Valid after a render call. */
typedef struct TriRenderInfo {
    int frame;
    int calls;
    int triangles;
    int programs;
    int pipelines;
} TriRenderInfo;
TriRenderInfo tri_renderer_info(TriRenderer* renderer);

/* window.innerWidth / innerHeight / devicePixelRatio equivalents. */
int   tri_window_inner_width(void);
int   tri_window_inner_height(void);
float tri_window_device_pixel_ratio(void);
/* window.addEventListener('resize', cb). */
void  tri_window_add_resize_listener(TriEventCallback callback, void* user);
/* Quit the app (desktop). */
void  tri_window_close(void);


#ifdef __cplusplus
}
#endif

#endif /* TRIDENT_H */
