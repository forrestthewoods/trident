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
float      tri_vec3_distance_to_squared(TriVector3 a, TriVector3 b);
TriVector3 tri_vec3_add_scaled_vector(TriVector3 v, TriVector3 a, float s); /* v + a * s */
TriVector3 tri_vec3_normalize(TriVector3 v);
TriVector3 tri_vec3_lerp(TriVector3 a, TriVector3 b, float t);
TriVector3 tri_vec3_apply_matrix4(TriVector3 v, const TriMatrix4* m);    /* with perspective divide */
TriVector3 tri_vec3_apply_matrix3(TriVector3 v, const TriMatrix3* m);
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
TriQuaternion tri_quat_set_from_unit_vectors(TriVector3 from, TriVector3 to); /* Quaternion.setFromUnitVectors */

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

/* Math.random() replacement: a fast, seedable generator (sfc32), so ports are
   reproducible. Returns [0, 1). The seed defaults to 1. */
double   tri_math_random(void);
void     tri_math_random_seed(uint32_t seed);
float    tri_rand_float(float low, float high);        /* MathUtils.randFloat */
float    tri_rand_float_spread(float range);           /* MathUtils.randFloatSpread */
int      tri_rand_int(int low, int high);              /* MathUtils.randInt, inclusive */
TriQuaternion tri_quat_random(void);                   /* Quaternion.random() */

/* ========================================================================== */
/*  Core: BufferAttribute and BufferGeometry                                   */
/* ========================================================================== */

typedef enum TriArrayType {
    TRI_FLOAT32 = 0,
    TRI_UINT16,
    TRI_UINT32,
    TRI_INT8,     /* Int8BufferAttribute */
    TRI_UINT8,    /* Uint8BufferAttribute */
    TRI_INT16,    /* Int16BufferAttribute */
    TRI_FLOAT16,  /* Float16BufferAttribute (stored as half floats) */
} TriArrayType;

/* Bytes per component of an array type. */
int tri_array_type_bytes(TriArrayType type);

typedef struct TriBufferAttribute {
    void*        array;      /* owned copy of the data */
    TriArrayType arrayType;
    int          itemSize;
    int          count;      /* number of items (array length / itemSize) */
    bool         normalized;
    int          meshPerAttribute; /* > 0 for instanced attributes */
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
/* new THREE.Int16BufferAttribute(data, itemSize, normalized) and friends: data is raw
   components of the given type, copied. Vertex attributes of any type render on the GPU
   (normalized integers read as -1..1 / 0..1, like WebGL). The GPU wants 2 or 4 components for
   8/16-bit types, so pad 3-component data (normals, colors) to 4. */
TriBufferAttribute* tri_buffer_attribute_new_typed(const void* data, TriArrayType type, int count, int itemSize, bool normalized);
/* Index attribute (three.js: geometry.setIndex([...])). Data is copied. */
TriBufferAttribute* tri_index_attribute_new(const uint32_t* data, int count);
void   tri_buffer_attribute_free(TriBufferAttribute* attr);
float  tri_buffer_attribute_get_x(const TriBufferAttribute* attr, int index);
float  tri_buffer_attribute_get_y(const TriBufferAttribute* attr, int index);
float  tri_buffer_attribute_get_z(const TriBufferAttribute* attr, int index);
void   tri_buffer_attribute_set_xyz(TriBufferAttribute* attr, int index, float x, float y, float z);
void   tri_buffer_attribute_set_xyzw(TriBufferAttribute* attr, int index, float x, float y, float z, float w);
/* new THREE.InstancedBufferAttribute(data, itemSize): one item per instance. */
TriBufferAttribute* tri_instanced_buffer_attribute_new(const float* data, int count, int itemSize);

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
void                tri_buffer_geometry_apply_matrix4(TriBufferGeometry* g, const TriMatrix4* m);
TriBufferGeometry*  tri_buffer_geometry_clone(const TriBufferGeometry* g);
TriBufferGeometry*  tri_buffer_geometry_to_non_indexed(const TriBufferGeometry* g);  /* geometry.toNonIndexed(): a new geometry */
/* BufferGeometryUtils.mergeGeometries(geometries, useGroups). All inputs need the same
   attributes and must all be indexed or all non-indexed. Returns NULL on mismatch. */
TriBufferGeometry*  tri_merge_geometries(TriBufferGeometry* const* geometries, int count, bool useGroups);
void                tri_buffer_geometry_center(TriBufferGeometry* g);
void                tri_buffer_geometry_scale(TriBufferGeometry* g, float x, float y, float z);
void                tri_buffer_geometry_translate(TriBufferGeometry* g, float x, float y, float z);
void                tri_buffer_geometry_rotate_x(TriBufferGeometry* g, float angle);
void                tri_buffer_geometry_rotate_y(TriBufferGeometry* g, float angle);
void                tri_buffer_geometry_rotate_z(TriBufferGeometry* g, float angle);
/* Axis-aligned bounds of the position attribute (geometry.computeBoundingBox()). */
void                tri_buffer_geometry_compute_bounding_box(TriBufferGeometry* g, TriVector3* min, TriVector3* max);
/* Frees CPU data and GPU buffers (three.js: geometry.dispose()). */
void                tri_buffer_geometry_dispose(TriBufferGeometry* g);

/* Box3 (axis-aligned box). Empty boxes have min = +Infinity, max = -Infinity. */
typedef struct TriBox3 { TriVector3 min, max; } TriBox3;
TriBox3    tri_box3(void);                                       /* new Box3() (empty) */
TriBox3    tri_box3_expand_by_point(TriBox3 box, TriVector3 point);
TriBox3    tri_box3_union(TriBox3 a, TriBox3 b);
TriBox3    tri_box3_apply_matrix4(TriBox3 box, const TriMatrix4* m);
/* box.setFromObject(object): world-space bounds of every mesh under object (precise = false). */
TriBox3    tri_box3_set_from_object(void* object);
TriVector3 tri_box3_get_size(TriBox3 box);
TriVector3 tri_box3_get_center(TriBox3 box);
bool       tri_box3_is_empty(TriBox3 box);

/* Built-in geometries. Same parameters, order and defaults as three.js. */
TriBufferGeometry* tri_box_geometry_new(float width, float height, float depth,
                                        int widthSegments, int heightSegments, int depthSegments);
TriBufferGeometry* tri_plane_geometry_new(float width, float height, int widthSegments, int heightSegments);
TriBufferGeometry* tri_sphere_geometry_new(float radius, int widthSegments, int heightSegments,
                                           float phiStart, float phiLength, float thetaStart, float thetaLength);
TriBufferGeometry* tri_torus_knot_geometry_new(float radius, float tube, int tubularSegments, int radialSegments, int p, int q);
TriBufferGeometry* tri_torus_geometry_new(float radius, float tube, int radialSegments, int tubularSegments, float arc);
/* three.js defaults: (1, 1, 1, 32, 1, false, 0, 2 * PI) */
TriBufferGeometry* tri_cylinder_geometry_new(float radiusTop, float radiusBottom, float height, int radialSegments,
                                             int heightSegments, bool openEnded, float thetaStart, float thetaLength);
/* (1, 1, 32, 1, false, 0, 2 * PI) */
TriBufferGeometry* tri_cone_geometry_new(float radius, float height, int radialSegments, int heightSegments,
                                         bool openEnded, float thetaStart, float thetaLength);
/* (1, 32, 0, 2 * PI) */
TriBufferGeometry* tri_circle_geometry_new(float radius, int segments, float thetaStart, float thetaLength);
/* (0.5, 1, 32, 1, 0, 2 * PI) */
TriBufferGeometry* tri_ring_geometry_new(float innerRadius, float outerRadius, int thetaSegments, int phiSegments,
                                         float thetaStart, float thetaLength);
/* new LatheGeometry(points, segments = 12, phiStart = 0, phiLength = 2 * PI); points NULL = three.js's default profile */
TriBufferGeometry* tri_lathe_geometry_new(const TriVector2* points, int pointCount, int segments, float phiStart, float phiLength);
/* (1, 1, 4, 8, 1) */
TriBufferGeometry* tri_capsule_geometry_new(float radius, float height, int capSegments, int radialSegments, int heightSegments);
/* new PolyhedronGeometry(vertices, indices, radius = 1, detail = 0) and the Platonic solids (radius = 1, detail = 0).
   Non-indexed; flat normals at detail 0, smooth above. */
TriBufferGeometry* tri_polyhedron_geometry_new(const float* vertices, int vertexCount, const uint32_t* indices, int indexCount,
                                               float radius, int detail);
TriBufferGeometry* tri_icosahedron_geometry_new(float radius, int detail);
TriBufferGeometry* tri_octahedron_geometry_new(float radius, int detail);
TriBufferGeometry* tri_tetrahedron_geometry_new(float radius, int detail);
TriBufferGeometry* tri_dodecahedron_geometry_new(float radius, int detail);
/* RoundedBoxGeometry addon: (1, 1, 1, 2, 0.1). Non-indexed. */
TriBufferGeometry* tri_rounded_box_geometry_new(float width, float height, float depth, int segments, float radius);

/* Curves, Path and Shape (three.js extras/core). 2D only. Points are kept in double
   precision internally, like JavaScript's Vector2.
       const shape = new THREE.Shape();          TriShape* shape = tri_shape_new();
       shape.moveTo(0, 0).lineTo(1, 0);          tri_path_move_to(shape, 0, 0); tri_path_line_to(shape, 1, 0);
       shape.holes.push(hole);                   tri_shape_add_hole(shape, hole);   (shape takes ownership)
   A Shape is a Path with holes; every tri_path_* function takes either. */
typedef enum TriCurveType {
    TRI_LINE_CURVE = 1, TRI_QUADRATIC_BEZIER_CURVE, TRI_CUBIC_BEZIER_CURVE, TRI_SPLINE_CURVE, TRI_ELLIPSE_CURVE,
} TriCurveType;
typedef struct TriCurve TriCurve;          /* opaque */
typedef struct TriPath TriPath;            /* Path / Shape (opaque) */
typedef TriPath TriShape;

TriPath*  tri_path_new(void);
TriPath*  tri_path_new_from_points(const TriVector2* points, int count);   /* new Path(points) */
TriShape* tri_shape_new(void);
TriShape* tri_shape_new_from_points(const TriVector2* points, int count);  /* new Shape(points) */
void      tri_path_move_to(TriPath* path, double x, double y);
void      tri_path_line_to(TriPath* path, double x, double y);
void      tri_path_quadratic_curve_to(TriPath* path, double aCPx, double aCPy, double aX, double aY);
void      tri_path_bezier_curve_to(TriPath* path, double aCP1x, double aCP1y, double aCP2x, double aCP2y, double aX, double aY);
void      tri_path_spline_thru(TriPath* path, const TriVector2* points, int count);
void      tri_path_arc(TriPath* path, double aX, double aY, double aRadius, double aStartAngle, double aEndAngle, bool aClockwise);
void      tri_path_absarc(TriPath* path, double aX, double aY, double aRadius, double aStartAngle, double aEndAngle, bool aClockwise);
void      tri_path_ellipse(TriPath* path, double aX, double aY, double xRadius, double yRadius,
                           double aStartAngle, double aEndAngle, bool aClockwise, double aRotation);
void      tri_path_absellipse(TriPath* path, double aX, double aY, double xRadius, double yRadius,
                              double aStartAngle, double aEndAngle, bool aClockwise, double aRotation);
void      tri_path_close_path(TriPath* path);                 /* CurvePath.closePath() */
void      tri_path_set_auto_close(TriPath* path, bool autoClose);
void      tri_shape_add_hole(TriShape* shape, TriPath* hole);  /* shape.holes.push(hole) */
int       tri_path_curve_count(const TriPath* path);
double    tri_path_get_length(TriPath* path);
/* getPoints(divisions = 12) / getSpacedPoints(divisions = 40): returns the count and a
   malloc'd array in *points (free it with free()). */
int       tri_path_get_points(TriPath* path, int divisions, TriVector2** points);
int       tri_path_get_spaced_points(TriPath* path, int divisions, TriVector2** points);
TriVector2 tri_path_get_point(TriPath* path, double t);
void      tri_path_dispose(TriPath* path);                    /* also frees a shape's holes */
/* ShapeUtils */
double    tri_shape_utils_area(const TriVector2* contour, int count);
bool      tri_shape_utils_is_clock_wise(const TriVector2* points, int count);
/* ShapeUtils.triangulateShape: returns the triangle count; *faces gets 3 indices per triangle (free()).
   Like three.js, a duplicated end point of the contour or a hole is dropped first. */
int       tri_shape_utils_triangulate_shape(const TriVector2* contour, int contourCount,
                                            const TriVector2* const* holes, const int* holeCounts, int holeCount, int** faces);

/* new ShapeGeometry(shape, curveSegments = 12). The _multi form takes an array of shapes
   and adds one group per shape, like passing an array in three.js. */
TriBufferGeometry* tri_shape_geometry_new(TriShape* shape, int curveSegments);
TriBufferGeometry* tri_shape_geometry_new_multi(TriShape* const* shapes, int count, int curveSegments);

/* ExtrudeGeometry options. Start from tri_extrude_geometry_options() (three.js defaults). */
typedef struct TriExtrudeGeometryOptions {
    int    curveSegments;   /* 12 */
    int    steps;           /* 1 */
    double depth;           /* 1 */
    bool   bevelEnabled;    /* true */
    double bevelThickness;  /* 0.2 */
    double bevelSize;       /* NAN = bevelThickness - 0.1 */
    double bevelOffset;     /* 0 */
    int    bevelSegments;   /* 3 */
} TriExtrudeGeometryOptions;   /* extrudePath and UVGenerator are not supported yet */
TriExtrudeGeometryOptions tri_extrude_geometry_options(void);
/* options NULL = defaults. Non-indexed, with groups 0 (caps) and 1 (sides) per shape. */
TriBufferGeometry* tri_extrude_geometry_new(TriShape* shape, const TriExtrudeGeometryOptions* options);
TriBufferGeometry* tri_extrude_geometry_new_multi(TriShape* const* shapes, int count, const TriExtrudeGeometryOptions* options);

/* FileLoader with responseType 'arraybuffer': the whole file, or NULL. Paths resolve like every
   loader (executable dir, assets/, the web build's preloaded files). Free with tri_file_free. */
void* tri_file_loader_load(const char* path, size_t* size);
void  tri_file_free(void* data);

/* BufferGeometryLoader: loads three.js's BufferGeometry JSON format (as written by
   geometry.toJSON()). Returns NULL on failure. Paths are relative to the executable
   (desktop) or the preloaded file system (web). */
TriBufferGeometry* tri_buffer_geometry_loader_load(const char* path);

/* ========================================================================== */
/*  Textures                                                                   */
/* ========================================================================== */

typedef enum TriWrapping {
    TRI_REPEAT_WRAPPING = 1000,
    TRI_CLAMP_TO_EDGE_WRAPPING = 1001,
    TRI_MIRRORED_REPEAT_WRAPPING = 1002,
} TriWrapping;

typedef enum TriTextureFilter {
    TRI_NEAREST_FILTER = 1003,
    TRI_NEAREST_MIPMAP_NEAREST_FILTER = 1004,
    TRI_NEAREST_MIPMAP_LINEAR_FILTER = 1005,
    TRI_LINEAR_FILTER = 1006,
    TRI_LINEAR_MIPMAP_NEAREST_FILTER = 1007,
    TRI_LINEAR_MIPMAP_LINEAR_FILTER = 1008,
} TriTextureFilter;

typedef enum TriTextureDataType {
    TRI_UNSIGNED_BYTE_TYPE = 1009,
    TRI_FLOAT_TYPE = 1015,
    TRI_HALF_FLOAT_TYPE = 1016,
} TriTextureDataType;

typedef enum TriPixelFormat {
    TRI_RED_FORMAT = 1028,
    TRI_RG_FORMAT = 1030,
    TRI_RGBA_FORMAT = 1023,
    TRI_DEPTH_FORMAT = 1026,
} TriPixelFormat;

typedef enum TriMapping {
    TRI_UV_MAPPING = 300,
    TRI_CUBE_REFLECTION_MAPPING = 301,
    TRI_EQUIRECTANGULAR_REFLECTION_MAPPING = 303,
} TriMapping;

typedef enum TriColorSpace {
    TRI_NO_COLOR_SPACE = 0,
    TRI_SRGB_COLOR_SPACE = 1,
    TRI_LINEAR_SRGB_COLOR_SPACE = 2,
} TriColorSpace;

typedef struct TriTextureImage {
    void* data;     /* width * height * depth * channels elements of `type` (owned) */
    int   width;
    int   height;
    int   depth;    /* Data3DTexture: number of slices (0 or 1 otherwise) */
} TriTextureImage;

typedef struct TriTexture {
    uint32_t           _magic;
    uint32_t           id;
    char               name[64];
    TriTextureImage    image;
    TriPixelFormat     format;       /* only RGBA is stored for loaded images */
    TriTextureDataType type;
    TriColorSpace      colorSpace;   /* SRGB for color maps (map, emissiveMap) */
    TriMapping         mapping;
    TriWrapping        wrapS, wrapT;
    TriTextureFilter   magFilter, minFilter;
    int                anisotropy;
    bool               generateMipmaps;
    bool               mipmapsAutoUpdate; /* default true; render targets regenerate mipmaps after each render */
    bool               flipY;        /* applied when the image is first uploaded */
    bool               needsUpdate;  /* set after changing image.data */
    int                version;
    /* uv transform (three.js Texture.offset/repeat/rotation/center/matrix) */
    TriVector2         offset;       /* default (0, 0) */
    TriVector2         repeat;       /* default (1, 1) */
    TriVector2         center;       /* default (0, 0) */
    float              rotation;     /* radians, around center */
    bool               matrixAutoUpdate; /* default true: matrix is rebuilt from the four above */
    TriMatrix3         matrix;       /* uv transform; elements are column-major like three.js */
    int                channel;      /* uv set: 0 = "uv", 1 = "uv1" */
    bool               isData3DTexture; /* Data3DTexture: image.depth slices, sampled with sampler3D */
    TriWrapping        wrapR;        /* Data3DTexture: default CLAMP_TO_EDGE */
    /* internal */
    struct TriRenderTarget* _renderTarget; /* set when this is a render target's texture */
    int                _depthTexture;      /* 1 when this is a render target's depth texture */
    uint32_t           _gpuImage, _gpuView, _gpuSampler;
    int                _gpuVersion;
    void*              _env;               /* prefiltered environment (internal) */
} TriTexture;

/* new THREE.DataTexture(data, width, height, format, type). The data is copied;
   pass NULL for zeros. RGBA_FORMAT with UNSIGNED_BYTE, HALF_FLOAT (uint16) or FLOAT. */
/* texture.updateMatrix(): matrix = setUvTransform(offset, repeat, rotation, center) */
void        tri_texture_update_matrix(TriTexture* texture);
TriTexture* tri_data_texture_new(const void* data, int width, int height, TriPixelFormat format, TriTextureDataType type);
/* new THREE.Data3DTexture(data, width, height, depth): RGBA_FORMAT, UNSIGNED_BYTE / HALF_FLOAT / FLOAT.
   Slices are stored one after another (x fastest, then y, then z). Filters default to NEAREST. */
TriTexture* tri_data3d_texture_new(const void* data, int width, int height, int depth, TriPixelFormat format, TriTextureDataType type);
/* TextureLoader: PNG, JPEG, BMP, TGA, GIF (first frame). flipY = true like three.js.
   The color space is left as NO_COLOR_SPACE: set SRGB for color maps, as three.js wants. */
TriTexture* tri_texture_loader_load(const char* path);
/* Same, from encoded bytes in memory (used by the glTF loader). */
TriTexture* tri_texture_loader_load_memory(const void* bytes, size_t size);
/* RGBELoader / HDRLoader: Radiance .hdr files, as HALF_FLOAT RGBA. */
TriTexture* tri_rgbe_loader_load(const char* path);
/* UltraHDRLoader: JPEG with an HDR gain map (.hdr.jpg), as HALF_FLOAT RGBA with mipmaps. */
TriTexture* tri_ultrahdr_loader_load(const char* path);
/* texture.clone(): copies the settings and the image data */
TriTexture* tri_texture_clone(const TriTexture* texture);
void        tri_texture_dispose(TriTexture* texture);

/* Render targets (three.js WebGLRenderTarget). */
typedef struct TriRenderTargetOptions {
    TriTextureDataType type;      /* default UNSIGNED_BYTE */
    TriPixelFormat     format;    /* default RGBA */
    TriTextureFilter   minFilter, magFilter; /* default LINEAR */
    TriWrapping        wrapS, wrapT;         /* default CLAMP_TO_EDGE */
    bool               depthBuffer;          /* default true */
    bool               noDepthBuffer;        /* set to turn the depth buffer off (zero-init friendly) */
    bool               depthTexture;         /* also expose depth as a texture */
    int                samples;              /* MSAA, default 0 */
    int                count;                /* color attachments, default 1 (max 4) */
    bool               generateMipmaps;      /* default false */
    int                mipmapCount;          /* levels to allocate (three.js: texture.mipmaps); 0 = 1, or a full chain with generateMipmaps */
    TriColorSpace      colorSpace;           /* default NO_COLOR_SPACE (linear) */
} TriRenderTargetOptions;

typedef struct TriRenderTarget {
    uint32_t    _magic;
    int         width, height;
    TriRenderTargetOptions options;
    TriTexture* texture;          /* textures[0] */
    TriTexture* textures[4];
    TriTexture* depthTexture;     /* when options.depthTexture */
    bool        isCube;           /* WebGLCubeRenderTarget: six faces, width == height */
    int         mipmapCount;      /* allocated levels */
    /* scissor / viewport (three.js uses the whole target by default) */
    struct { int x, y, z, w; } viewport;
    /* internal */
    uint32_t    _colorImages[4], _colorViews[4], _resolveImages[4], _resolveViews[4];
    uint32_t    _depthImage, _depthView;
    int         _gpuWidth, _gpuHeight;
    uint32_t*   _levelViews;      /* color attachment per (face, level), created on use */
    uint32_t    _scratchImage, _scratchView; /* mipmap generation */
    uint32_t*   _scratchLevelViews;
} TriRenderTarget;

TriRenderTarget* tri_render_target_new(int width, int height, const TriRenderTargetOptions* options);
void             tri_render_target_set_size(TriRenderTarget* target, int width, int height);
/* new THREE.WebGLCubeRenderTarget(size, options). Render a face with
   tri_renderer_set_render_target_face or a TriCubeCamera; sample it as a samplerCube. */
TriRenderTarget* tri_cube_render_target_new(int size, const TriRenderTargetOptions* options);
void             tri_render_target_dispose(TriRenderTarget* target);

/* ========================================================================== */
/*  Materials                                                                  */
/* ========================================================================== */

typedef enum TriMaterialType {
    TRI_MESH_BASIC_MATERIAL = 1,
    TRI_MESH_LAMBERT_MATERIAL,
    TRI_MESH_PHONG_MATERIAL,
    TRI_MESH_NORMAL_MATERIAL,
    TRI_MESH_STANDARD_MATERIAL,
    TRI_SHADER_MATERIAL,
    TRI_LINE_BASIC_MATERIAL,
} TriMaterialType;

typedef enum TriBlending {
    TRI_NO_BLENDING = 0,
    TRI_NORMAL_BLENDING = 1,
    TRI_ADDITIVE_BLENDING = 2,
} TriBlending;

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
    bool            needsUpdate;\
    TriBlending     blending;   \
    bool            colorWrite; \
    bool            vertexColors; \
    float           alphaTest;  \
    bool            fog;        \
    bool            toneMapped; \
    bool            flatShading;\
    bool            wireframe;  \
    bool            premultipliedAlpha; \
    char            name[64]

typedef struct TriMaterial { TRI_MATERIAL_FIELDS; } TriMaterial;

typedef struct TriMeshBasicMaterial {
    TRI_MATERIAL_FIELDS;
    TriColor    color;           /* default white */
    TriTexture* map;
    TriTexture* aoMap;
    float       aoMapIntensity;  /* default 1 */
    TriTexture* lightMap;        /* baked irradiance; usually texture.channel = 1 (uv1) */
    float       lightMapIntensity; /* default 1 */
} TriMeshBasicMaterial;

typedef struct TriMeshLambertMaterial {
    TRI_MATERIAL_FIELDS;
    TriColor    color;           /* default white */
    TriColor    emissive;        /* default black */
    float       emissiveIntensity;
    TriTexture* map;
    TriTexture* emissiveMap;
    TriTexture* normalMap;
    TriVector2  normalScale;     /* default (1, 1) */
    TriTexture* aoMap;
    float       aoMapIntensity;
    TriTexture* lightMap;        /* baked irradiance; usually texture.channel = 1 (uv1) */
    float       lightMapIntensity; /* default 1 */
} TriMeshLambertMaterial;

typedef struct TriMeshPhongMaterial {
    TRI_MATERIAL_FIELDS;
    TriColor color;           /* default white */
    TriColor emissive;        /* default black */
    float    emissiveIntensity;
    TriColor specular;        /* default 0x111111 */
    float    shininess;       /* default 30 */
    TriTexture* map;
    TriTexture* emissiveMap;
    TriTexture* normalMap;
    TriVector2  normalScale;
    TriTexture* aoMap;
    float       aoMapIntensity;
    TriTexture* lightMap;        /* baked irradiance; usually texture.channel = 1 (uv1) */
    float       lightMapIntensity; /* default 1 */
} TriMeshPhongMaterial;

typedef struct TriMeshNormalMaterial {
    TRI_MATERIAL_FIELDS;
    TriTexture* normalMap;
    TriVector2  normalScale;
} TriMeshNormalMaterial;

typedef struct TriLineBasicMaterial {
    TRI_MATERIAL_FIELDS;
    TriColor color;      /* default white */
    float    linewidth;  /* always 1, like WebGL */
} TriLineBasicMaterial;

typedef struct TriMeshStandardMaterial {
    TRI_MATERIAL_FIELDS;
    TriColor    color;            /* default white */
    float       roughness;        /* default 1 */
    float       metalness;        /* default 0 */
    TriTexture* map;
    TriTexture* roughnessMap;     /* green channel */
    TriTexture* metalnessMap;     /* blue channel */
    TriTexture* normalMap;
    TriVector2  normalScale;      /* default (1, 1) */
    TriTexture* aoMap;            /* red channel */
    float       aoMapIntensity;   /* default 1 */
    TriColor    emissive;         /* default black */
    float       emissiveIntensity;
    TriTexture* emissiveMap;
    TriTexture* envMap;           /* overrides scene.environment */
    float       envMapIntensity;  /* default 1 */
    TriTexture* lightMap;        /* baked irradiance; usually texture.channel = 1 (uv1) */
    float       lightMapIntensity; /* default 1 */
} TriMeshStandardMaterial;

/* ShaderMaterial. three.js takes GLSL strings at runtime; trident compiles them ahead of time
   for every backend: put the vertexShader and fragmentShader in a .glsl file and run
   tools/compile_shader_material.py on it (see the tool for the file layout). That writes a
   header with a `tri_shader_<name>` TriShaderSource per program. The shaders can stay in
   three.js's WebGL dialect: loose uniforms, sampler2D, varying, gl_FragColor, and the
   built-ins projectionMatrix, modelViewMatrix, modelMatrix, viewMatrix, normalMatrix,
   cameraPosition, position, normal and uv.

   material.uniforms.time.value = t   ->   tri_shader_material_set_float(material, "time", t)  */
typedef enum TriShaderUniformType {
    TRI_UNIFORM_FLOAT = 1, TRI_UNIFORM_VEC2, TRI_UNIFORM_VEC3, TRI_UNIFORM_VEC4,
    TRI_UNIFORM_MAT3, TRI_UNIFORM_MAT4, TRI_UNIFORM_INT, TRI_UNIFORM_BOOL,
} TriShaderUniformType;

/* Generated data, read by the renderer. */
typedef struct TriShaderAttributeInfo { const char* name; uint8_t components; uint8_t live; } TriShaderAttributeInfo;
typedef struct TriShaderUniformInfo {
    const char* name;
    uint8_t     type;      /* TriShaderUniformType */
    uint8_t     stage;     /* 0 vertex, 1 fragment */
    uint16_t    offset;    /* std140 byte offset in the stage's uniform block */
    uint16_t    count;     /* array length */
    uint8_t     builtin;   /* set by the renderer: 1 projectionMatrix ... 7 internal */
    uint8_t     live;      /* the compiled shader reads the block */
} TriShaderUniformInfo;
typedef struct TriShaderTextureInfo {
    const char* name;
    uint8_t     stage, slot, cube;
    const char* glslName;  /* combined sampler name in the GL backends */
    uint8_t     live;
} TriShaderTextureInfo;
typedef struct TriShaderSource {
    const char* name;
    const char* vertex[4];    /* glsl410, glsl300es, hlsl5, metal_macos */
    const char* fragment[4];
    int                           attributeCount;
    const TriShaderAttributeInfo* attributes;  /* index = vertex attribute slot */
    uint16_t                      blockSize[2]; /* 0 = stage has no live uniform block */
    const char*                   blockGlslName[2];
    int                           uniformCount;
    const TriShaderUniformInfo*   uniforms;
    int                           textureCount;
    const TriShaderTextureInfo*   textures;
} TriShaderSource;

#define TRI_MAX_SHADER_TEXTURES 8

typedef struct TriShaderMaterial {
    TRI_MATERIAL_FIELDS;
    const TriShaderSource* shader;
    uint8_t*    uniformData[2];  /* std140 blocks, vertex and fragment */
    TriTexture* textures[TRI_MAX_SHADER_TEXTURES];
} TriShaderMaterial;

/* three.js ShaderMaterial defaults: fog, lights false; toneMapped true. */
TriShaderMaterial* tri_shader_material_new(const TriShaderSource* shader);
/* Setters match by uniform name and return false (with a warning) if the shader has no such
   uniform. Uniforms that the compiler removed as unused are accepted silently. */
bool tri_shader_material_set_float(TriShaderMaterial* m, const char* name, float v);
bool tri_shader_material_set_int(TriShaderMaterial* m, const char* name, int v);
bool tri_shader_material_set_bool(TriShaderMaterial* m, const char* name, bool v);
bool tri_shader_material_set_vec2(TriShaderMaterial* m, const char* name, TriVector2 v);
bool tri_shader_material_set_vec3(TriShaderMaterial* m, const char* name, TriVector3 v);
bool tri_shader_material_set_vec4(TriShaderMaterial* m, const char* name, TriVector4 v);
bool tri_shader_material_set_color(TriShaderMaterial* m, const char* name, TriColor v); /* vec3 */
bool tri_shader_material_set_mat3(TriShaderMaterial* m, const char* name, const TriMatrix3* v);
bool tri_shader_material_set_mat4(TriShaderMaterial* m, const char* name, const TriMatrix4* v);
/* vec4 / mat4 arrays: `count` elements of 4 / 16 floats starting at element `first` */
bool tri_shader_material_set_array(TriShaderMaterial* m, const char* name, int first, int count, const float* values);
bool tri_shader_material_set_texture(TriShaderMaterial* m, const char* name, TriTexture* texture);

TriMeshBasicMaterial*   tri_mesh_basic_material_new(void);
TriMeshLambertMaterial* tri_mesh_lambert_material_new(void);
TriMeshPhongMaterial*   tri_mesh_phong_material_new(void);
TriMeshNormalMaterial*  tri_mesh_normal_material_new(void);
TriMeshStandardMaterial* tri_mesh_standard_material_new(void);
TriLineBasicMaterial*   tri_line_basic_material_new(void);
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
    TRI_SPOT_LIGHT,
    TRI_HEMISPHERE_LIGHT,
    TRI_INSTANCED_MESH,
    TRI_SKINNED_MESH,
    TRI_BONE,
    TRI_LINE_SEGMENTS,
    TRI_LINE,
    TRI_CAMERA_HELPER,
    TRI_CUBE_CAMERA,
    TRI_SKELETON_HELPER,
    TRI_LIGHT_PROBE_GRID,
} TriObjectType;

typedef enum TriFogType { TRI_FOG_NONE = 0, TRI_FOG_LINEAR = 1, TRI_FOG_EXP2 = 2 } TriFogType;

/* three.js Fog and FogExp2 in one struct. */
typedef struct TriFog {
    TriFogType type;
    TriColor   color;
    float      near, far;   /* Fog */
    float      density;     /* FogExp2 */
} TriFog;

TriFog tri_fog(uint32_t hex, float near, float far);       /* new THREE.Fog(color, near, far) */
TriFog tri_fog_exp2(uint32_t hex, float density);          /* new THREE.FogExp2(color, density) */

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
    TriColor    background;
    bool        hasBackground;
    /* three.js: scene.background = texture (equirectangular or cube). Wins over the color. */
    TriTexture* backgroundTexture;
    float       backgroundIntensity;   /* default 1 */
    float       backgroundBlurriness;  /* default 0 */
    /* three.js: scene.environment. Image-based lighting for MeshStandardMaterial. */
    TriTexture* environment;
    float       environmentIntensity;  /* default 1 */
    TriFog      fog;                   /* fog.type NONE = no fog */
} TriScene;

#define TRI_MESH_FIELDS                \
    TRI_OBJECT3D_FIELDS;               \
    TriBufferGeometry* geometry;       \
    TriMaterial*       material

typedef struct TriMesh { TRI_MESH_FIELDS; } TriMesh;

/* Line (strip) and LineSegments (pairs) share the Mesh layout. */
typedef struct TriLineSegments { TRI_MESH_FIELDS; } TriLineSegments;
typedef struct TriLine { TRI_MESH_FIELDS; } TriLine;

typedef struct TriInstancedMesh {
    TRI_MESH_FIELDS;
    int                 count;          /* instances drawn; <= the count it was created with */
    TriBufferAttribute* instanceMatrix; /* 16 floats per instance */
    TriBufferAttribute* instanceColor;  /* NULL until set_color_at is first called */
} TriInstancedMesh;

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

struct TriLightShadow;
#define TRI_LIGHT_FIELDS     \
    TRI_OBJECT3D_FIELDS;     \
    TriColor color;          \
    float    intensity;      \
    struct TriLightShadow* shadow  /* DirectionalLight and SpotLight only */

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

typedef struct TriSpotLight {
    TRI_LIGHT_FIELDS;
    TriObject3D* target;
    float distance; /* default 0 (infinite) */
    float angle;    /* default PI / 3 */
    float penumbra; /* default 0 */
    float decay;    /* default 2 */
} TriSpotLight;

typedef struct TriHemisphereLight {
    TRI_LIGHT_FIELDS;
    TriColor groundColor;
} TriHemisphereLight;

/* LightProbeGrid (three.js addons/lighting/LightProbeGridWebGL.js): a 3D grid of L2 spherical
   harmonics irradiance probes, sampled per fragment by lit materials (Lambert, Phong, Standard)
   for position-dependent diffuse light. The volume is centered on `position`, one cell per probe
   with the probe at the cell center. `texture` is three.js's atlas: RGBA, resolution.x by
   resolution.y by 7 * (resolution.z + 2) slices (seven packed SH sub-volumes, each padded by a
   copy of its first and last slice). trident draws one grid per render (the highest priority).
   bake() (GPU cube-map capture) is not ported yet: fill the probes from your own data with
   tri_light_probe_grid_set_coefficients. The grid owns its texture. */
typedef struct TriLightProbeGrid {
    TRI_LIGHT_FIELDS;
    float       width, height, depth;   /* full size of the volume */
    TriVector3  resolution;             /* probes along x, y, z */
    TriBox3     boundingBox;            /* world volume lit by the grid (updateBoundingBox) */
    int         priority;
    TriTexture* texture;                /* NULL until filled */
} TriLightProbeGrid;

/* CameraHelper: a LineSegments that draws a camera's frustum. Like three.js it follows the
   camera's matrixWorld, and update() re-reads its projection. The helper owns its geometry
   and material. */
typedef struct TriCameraHelper {
    TRI_MESH_FIELDS;
    TriCamera* camera;
} TriCameraHelper;

/* CubeCamera: six 90 degree cameras (children) that render a scene into a cube render target. */
typedef struct TriCubeCamera {
    TRI_OBJECT3D_FIELDS;
    TriRenderTarget* renderTarget;
    int              activeMipmapLevel;
} TriCubeCamera;

/* Bone: an Object3D that a Skeleton drives. */
typedef struct TriBone { TRI_OBJECT3D_FIELDS; } TriBone;

/* Skeleton(bones, boneInverses). boneMatrices holds bone.matrixWorld * boneInverse per bone
   after update(); the renderer calls update() once per frame for every visible SkinnedMesh. */
typedef struct TriSkeleton {
    TriBone**   bones;
    int         boneCount;
    TriMatrix4* boneInverses;
    float*      boneMatrices;      /* 16 floats per bone, padded to the bone texture size */
    int         boneTextureSize;   /* computeBoneTexture(): square RGBA32F texture */
    uint32_t    id;
    /* internal */
    uint32_t    _gpuImage, _gpuView;
    uint64_t    _frame, _gpuFrame;
} TriSkeleton;

/* bones are copied (not owned); boneInverses may be NULL (calculateInverses()) */
TriSkeleton* tri_skeleton_new(TriBone* const* bones, int boneCount, const TriMatrix4* boneInverses);
void         tri_skeleton_calculate_inverses(TriSkeleton* skeleton);
void         tri_skeleton_pose(TriSkeleton* skeleton);
void         tri_skeleton_update(TriSkeleton* skeleton);
TriBone*     tri_skeleton_get_bone_by_name(const TriSkeleton* skeleton, const char* name);
/* skeleton.dispose() plus freeing the struct (bones are not freed) */
void         tri_skeleton_dispose(TriSkeleton* skeleton);

typedef enum TriBindMode { TRI_ATTACHED_BIND_MODE = 0, TRI_DETACHED_BIND_MODE = 1 } TriBindMode;

/* SkinnedMesh: geometry needs skinIndex and skinWeight (4 floats per vertex). */
typedef struct TriSkinnedMesh {
    TRI_MESH_FIELDS;
    TriBindMode  bindMode;          /* default TRI_ATTACHED_BIND_MODE */
    TriMatrix4   bindMatrix;
    TriMatrix4   bindMatrixInverse;
    TriSkeleton* skeleton;          /* not owned */
} TriSkinnedMesh;

/* SkeletonHelper(object): lines from each bone to its parent bone (blue to green). */
typedef struct TriSkeletonHelper {
    TRI_MESH_FIELDS;
    TriObject3D* root;
    TriBone**    bones;
    int          boneCount;
} TriSkeletonHelper;

/* light.shadow (DirectionalLight and SpotLight). Set light->castShadow = true and
   renderer->shadowMap.enabled = true, like three.js. */
typedef struct TriLightShadow {
    TriCamera*       camera;      /* OrthographicCamera(-5,5,5,-5,0.5,500) or PerspectiveCamera(50,1,0.5,500) */
    TriVector2       mapSize;     /* default 512 x 512 */
    float            bias;        /* default 0 */
    float            normalBias;  /* default 0 */
    float            radius;      /* default 1 */
    float            intensity;   /* default 1 */
    float            focus;       /* spot lights, default 1 */
    int              blurSamples; /* VSMShadowMap blur taps, default 8 */
    float            lightSize;   /* PCSS: angular diameter in radians for directional lights (the sun
                                     is ~0.0093), emitter width in world units for spot lights;
                                     default 0.02 */
    float            maxRadius;   /* PCSS: largest filter radius in shadow-map texels, default 24 */
    bool             autoUpdate;  /* default true */
    bool             needsUpdate;
    TriMatrix4       matrix;      /* world -> shadow map, updated by the renderer */
    TriRenderTarget* map;         /* created by the renderer; map->depthTexture holds the depth
                                     (VSMShadowMap: map->texture holds the blurred mean / std dev) */
    TriRenderTarget* mapPass;     /* VSMShadowMap: vertical blur target */
    TriRenderTarget* _mapDepth;   /* VSMShadowMap: depth captured before the blur */
} TriLightShadow;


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
TriSpotLight*          tri_spot_light_new(uint32_t hexColor, float intensity, float distance, float angle, float penumbra, float decay);
TriHemisphereLight*    tri_hemisphere_light_new(uint32_t skyColor, uint32_t groundColor, float intensity);
/* new LightProbeGridWebGL(width, height, depth, widthProbes, heightProbes, depthProbes); a probe
   count of 0 means three.js's default, max(1, round(size)). */
TriLightProbeGrid*     tri_light_probe_grid_new(float width, float height, float depth, int widthProbes, int heightProbes, int depthProbes);
TriVector3             tri_light_probe_grid_get_probe_position(const TriLightProbeGrid* grid, int ix, int iy, int iz);
void                   tri_light_probe_grid_update_bounding_box(TriLightProbeGrid* grid);
/* trident addition (three.js fills the atlas in bake()): set every probe's 9 RGB L2 SH
   irradiance coefficients, in three.js's order and scale (the shader evaluates
   c0 * 0.886227 + c1 * 1.023328 * y + ...). `coefficients` holds 27 floats per probe, probes
   ordered x fastest, then y, then z. Builds the HALF_FLOAT atlas texture with linear filtering. */
void                   tri_light_probe_grid_set_coefficients(TriLightProbeGrid* grid, const float* coefficients);
TriInstancedMesh*      tri_instanced_mesh_new(TriBufferGeometry* geometry, void* material, int count);
TriLineSegments*       tri_line_segments_new(TriBufferGeometry* geometry, void* material);
TriLine*               tri_line_new(TriBufferGeometry* geometry, void* material);
TriCameraHelper*       tri_camera_helper_new(void* camera);
TriCubeCamera*         tri_cube_camera_new(float near, float far, TriRenderTarget* renderTarget);
struct TriRenderer;
/* cubeCamera.update(renderer, scene): renders the six faces of renderTarget. */
void                   tri_cube_camera_update(TriCubeCamera* cubeCamera, struct TriRenderer* renderer, void* scene);
void                   tri_camera_helper_update(TriCameraHelper* helper);
TriBone*               tri_bone_new(void);
TriSkinnedMesh*        tri_skinned_mesh_new(TriBufferGeometry* geometry, void* material);
/* skinnedMesh.bind(skeleton, bindMatrix); bindMatrix NULL = the mesh's current matrixWorld,
   after calculating the skeleton's inverses (like three.js with bindMatrix undefined) */
void                   tri_skinned_mesh_bind(TriSkinnedMesh* mesh, TriSkeleton* skeleton, const TriMatrix4* bindMatrix);
void                   tri_skinned_mesh_pose(TriSkinnedMesh* mesh);
void                   tri_skinned_mesh_normalize_skin_weights(TriSkinnedMesh* mesh);
/* getVertexPosition(index): the skinned, mesh-local position of a vertex */
TriVector3             tri_skinned_mesh_get_vertex_position(const TriSkinnedMesh* mesh, int index);
TriSkeletonHelper*     tri_skeleton_helper_new(void* object);
void                   tri_instanced_mesh_set_matrix_at(TriInstancedMesh* mesh, int index, const TriMatrix4* matrix);
TriMatrix4             tri_instanced_mesh_get_matrix_at(const TriInstancedMesh* mesh, int index);
void                   tri_instanced_mesh_set_color_at(TriInstancedMesh* mesh, int index, TriColor color);
TriColor               tri_instanced_mesh_get_color_at(const TriInstancedMesh* mesh, int index);
/* object.applyMatrix4(m): multiplies the object's local transform by m. */
void                   tri_object3d_apply_matrix4(void* object, const TriMatrix4* m);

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

typedef enum TriToneMapping {
    TRI_NO_TONE_MAPPING = 0,
    TRI_LINEAR_TONE_MAPPING = 1,
    TRI_REINHARD_TONE_MAPPING = 2,
    TRI_CINEON_TONE_MAPPING = 3,
    TRI_ACES_FILMIC_TONE_MAPPING = 4,
    TRI_AGX_TONE_MAPPING = 6,
    TRI_NEUTRAL_TONE_MAPPING = 7,
} TriToneMapping;

typedef enum TriShadowMapType {
    TRI_BASIC_SHADOW_MAP = 0,
    TRI_PCF_SHADOW_MAP = 1,
    TRI_PCF_SOFT_SHADOW_MAP = 2, /* deprecated in three.js; treated as PCF */
    TRI_VSM_SHADOW_MAP = 3,
    /* trident addition (three.js has no built-in PCSS): percentage-closer soft shadows. A blocker
       search sets the filter size per pixel, so contact shadows stay sharp and widen with
       distance from the caster. The light's size is shadow.lightSize. */
    TRI_PCSS_SHADOW_MAP = 100,
} TriShadowMapType;

typedef struct TriRendererParameters {
    bool antialias;  /* default false, like three.js */
    bool alpha;      /* reserved */
    /* outputBufferType: HALF_FLOAT (or FLOAT) renders the scene into an internal HDR target and
       applies tone mapping and the output color space in a final pass, after the effects given
       to tri_renderer_set_effects. 0 means UNSIGNED_BYTE (the default: tone map per material). */
    TriTextureDataType outputBufferType;
} TriRendererParameters;

/* WebGLRenderer. Fields mirror three.js and may be set directly. */
typedef struct TriRenderer {
    TriToneMapping toneMapping;          /* default NO_TONE_MAPPING */
    float          toneMappingExposure;  /* default 1 */
    TriColorSpace  outputColorSpace;     /* default SRGB_COLOR_SPACE */
    bool           autoClear;            /* default true */
    struct {
        bool             enabled;        /* default false */
        TriShadowMapType type;           /* default PCF_SHADOW_MAP */
        bool             autoUpdate;     /* default true */
        bool             needsUpdate;
    } shadowMap;
    struct TriRendererInternal* _internal;
} TriRenderer;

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
/* setClearColor(color, alpha) with a Color (linear), getClearColor(), get/setClearAlpha() */
void     tri_renderer_set_clear_color_value(TriRenderer* renderer, TriColor color, float alpha);
TriColor tri_renderer_get_clear_color(TriRenderer* renderer);
float    tri_renderer_get_clear_alpha(TriRenderer* renderer);
void     tri_renderer_set_clear_alpha(TriRenderer* renderer, float alpha);
void  tri_renderer_set_title(TriRenderer* renderer, const char* title); /* window title (desktop) */
void  tri_renderer_render(TriRenderer* renderer, void* scene, void* camera);
/* renderer.setEffects( [ pass, ... ] ): post-processing applied to the HDR scene buffer when
   rendering to the screen. Needs outputBufferType HALF_FLOAT or FLOAT. The array is copied;
   the passes are not owned. If the first pass is a RenderPass it renders the scene itself.
   Tone mapping and color space conversion are applied after the last effect (no OutputPass). */
void  tri_renderer_set_effects(TriRenderer* renderer, void* const* passes, int count);
/* renderer.setRenderTarget(target): NULL renders to the screen. */
void  tri_renderer_set_render_target(TriRenderer* renderer, TriRenderTarget* target);
TriRenderTarget* tri_renderer_get_render_target(TriRenderer* renderer);
/* renderer.setRenderTarget(target, activeCubeFace, activeMipmapLevel) */
void  tri_renderer_set_render_target_face(TriRenderer* renderer, TriRenderTarget* target, int activeCubeFace, int activeMipmapLevel);
int   tri_renderer_get_active_cube_face(TriRenderer* renderer);
int   tri_renderer_get_active_mipmap_level(TriRenderer* renderer);
void  tri_renderer_clear(TriRenderer* renderer);
void  tri_renderer_clear_depth(TriRenderer* renderer);
void  tri_renderer_clear_color(TriRenderer* renderer);
void  tri_renderer_set_viewport(TriRenderer* renderer, int x, int y, int width, int height);
void  tri_renderer_set_scissor(TriRenderer* renderer, int x, int y, int width, int height);
void  tri_renderer_set_scissor_test(TriRenderer* renderer, bool enabled);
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
/* performance.now(): milliseconds since the app started (the fixed test clock when
   TRI_FIXED_TIMESTEP_MS / ?fixedStep is set). */
double tri_performance_now(void);
/* new URLSearchParams(location.search).get(name): the page's query string on the web, the
   environment variable TRI_URL_<name> on desktop. NULL when absent. */
const char* tri_url_search_param(const char* name);
/* Quit the app (desktop). */
void  tri_window_close(void);

/* Input events, delivered in CSS pixels like DOM events. */
typedef enum TriEventType {
    TRI_EVENT_POINTER_DOWN = 1,
    TRI_EVENT_POINTER_MOVE,
    TRI_EVENT_POINTER_UP,
    TRI_EVENT_WHEEL,
    TRI_EVENT_KEY_DOWN,
    TRI_EVENT_KEY_UP,
    TRI_EVENT_POINTER_LOCK_CHANGE,   /* document 'pointerlockchange': check tri_document_pointer_locked() */
} TriEventType;

typedef struct TriEvent {
    TriEventType type;
    float clientX, clientY;   /* pointer position */
    float movementX, movementY;
    int   button;             /* 0 left, 1 middle, 2 right */
    int   buttons;            /* bitmask: 1 left, 2 right, 4 middle */
    float deltaY;             /* wheel, in pixels (positive = scroll down) */
    int   pointerId;          /* touches use their identifier; the mouse is 0 */
    int   keyCode;            /* key events: sokol/GLFW-style key code (ASCII for letters/digits) */
    const char* code;         /* key events: DOM KeyboardEvent.code ("KeyW", "Space", "ArrowUp", ...) */
    bool  repeat;             /* key events: auto-repeat */
    bool  ctrlKey, shiftKey, altKey, metaKey;
} TriEvent;

typedef void (*TriInputCallback)(const TriEvent* event, void* user);
/* element.requestPointerLock() / document.exitPointerLock() / document.pointerLockElement !== null.
   The web grants the lock on the next click or key press. Escape leaves the lock (desktop too). */
void tri_document_request_pointer_lock(void);
void tri_document_exit_pointer_lock(void);
bool tri_document_pointer_locked(void);
/* Whether a key is held (sokol key code, ASCII for letters/digits). Cleared when the window loses focus. */
bool tri_keyboard_is_down(int keyCode);
/* domElement.addEventListener(...) for all pointer, wheel and key events. */
void tri_window_add_event_listener(TriInputCallback callback, void* user);

/* ========================================================================== */
/*  Overlay UI (trident-specific: three.js demos use HTML for menus and labels)   */
/* ========================================================================== */

/* Immediate mode: call these every frame from the animation loop; trident draws them over
   the frame after everything else, in call order. Coordinates are CSS pixels from the
   top-left corner (like DOM layout); colors are 0xRRGGBB plus an alpha. Widgets respond to the
   left mouse button / touch while the pointer is not locked. Text uses an embedded font
   (Space Grotesk, SIL OFL 1.1) as a signed-distance field, so any size stays sharp. */
typedef enum TriUiAlign { TRI_UI_ALIGN_LEFT, TRI_UI_ALIGN_CENTER, TRI_UI_ALIGN_RIGHT } TriUiAlign;
void  tri_ui_rect(float x, float y, float width, float height, float radius, uint32_t rgb, float alpha);
/* y is the top of the line box (tri_ui_line_height(size) tall) */
void  tri_ui_text(float x, float y, float size, uint32_t rgb, float alpha, const char* text);
void  tri_ui_text_aligned(float x, float y, float width, float size, TriUiAlign align, uint32_t rgb, float alpha,
                          const char* text);
float tri_ui_text_width(float size, const char* text);
float tri_ui_line_height(float size);
/* true on the frame a click (press and release inside) completes */
bool  tri_ui_button(const char* label, float x, float y, float width, float height);
/* flips *value on click; returns true when it changed */
bool  tri_ui_toggle(const char* label, bool* value, float x, float y, float width, float height);
/* drag to set *value in [min, max]; returns true when it changed */
bool  tri_ui_slider(const char* label, float* value, float min, float max, float x, float y, float width, float height);
bool  tri_ui_hovered(float x, float y, float width, float height);
/* whether the pointer is over (or pressing) a widget: skip your own click handling then */
bool  tri_ui_wants_pointer(void);

/* ========================================================================== */
/*  Addons: OrbitControls, Timer, GLTFLoader, ShadowMapViewer, PMREMGenerator, Stats                                              */
/* ========================================================================== */

/* Sphere and Capsule (examples/jsm/math/Capsule.js) as plain values. */
typedef struct TriSphere { TriVector3 center; float radius; } TriSphere;
TriSphere  tri_sphere(TriVector3 center, float radius);
typedef struct TriCapsule { TriVector3 start, end; float radius; } TriCapsule;
/* new Capsule(start, end, radius); three.js defaults: (0,0,0), (0,1,0), 1 */
TriCapsule tri_capsule(TriVector3 start, TriVector3 end, float radius);
TriVector3 tri_capsule_get_center(TriCapsule capsule);
void       tri_capsule_translate(TriCapsule* capsule, TriVector3 v);
bool       tri_capsule_intersects_box(TriCapsule capsule, TriBox3 box);

/* Octree (examples/jsm/math/Octree.js): triangle soup for capsule / sphere / box / ray
   collision, as used by three.js's games_fps example. */
typedef struct TriOctreeResult { bool hit; TriVector3 normal; float depth; } TriOctreeResult;  /* false in three.js = !hit */
typedef struct TriOctreeRayResult { bool hit; float distance; TriVector3 position; int triangle; } TriOctreeRayResult;
typedef struct TriOctree {
    int     trianglesPerLeaf;   /* default 8 */
    int     maxLevel;           /* default 16 */
    TriBox3 box;                /* set by build() */
    int     triangleCount;
    struct TriOctreeInternal* _internal;
} TriOctree;
TriOctree*         tri_octree_new(void);
void               tri_octree_add_triangle(TriOctree* octree, TriVector3 a, TriVector3 b, TriVector3 c);
void               tri_octree_build(TriOctree* octree);
/* octree.fromGraphNode(group): every mesh under group, in world space, then build() */
void               tri_octree_from_graph_node(TriOctree* octree, void* group);
TriOctreeResult    tri_octree_capsule_intersect(TriOctree* octree, TriCapsule capsule);
TriOctreeResult    tri_octree_sphere_intersect(TriOctree* octree, TriSphere sphere);
TriOctreeResult    tri_octree_box_intersect(TriOctree* octree, TriBox3 box);
TriOctreeRayResult tri_octree_ray_intersect(TriOctree* octree, TriVector3 origin, TriVector3 direction);
bool               tri_octree_get_triangle(const TriOctree* octree, int index, TriVector3* a, TriVector3* b, TriVector3* c);
/* every sub-tree box, depth first (for an OctreeHelper); returns the total count */
int                tri_octree_get_boxes(const TriOctree* octree, TriBox3* boxes, int max);
/* OctreeHelper (examples/jsm/helpers/OctreeHelper.js): LineSegments outlining every octree box.
   new OctreeHelper(octree, color = 0xffff00). update() rebuilds it after the octree changes. */
TriLineSegments*   tri_octree_helper_new(TriOctree* octree, uint32_t color);
void               tri_octree_helper_update(TriLineSegments* helper, TriOctree* octree);
void               tri_octree_helper_dispose(TriLineSegments* helper);  /* geometry and material */
void               tri_octree_clear(TriOctree* octree);
void               tri_octree_dispose(TriOctree* octree);

/* PointerLockControls (examples/jsm/controls/PointerLockControls.js): mouse look while the
   pointer is locked. lock() asks for the lock (granted on the next click or key on the web).
   Listen for changes with onLock / onUnlock / onChange (three.js: 'lock', 'unlock', 'change'). */
typedef struct TriPointerLockControls {
    TriCamera* object;
    bool  enabled;          /* default true */
    bool  isLocked;
    float minPolarAngle;    /* default 0 */
    float maxPolarAngle;    /* default PI */
    float pointerSpeed;     /* default 1 */
    void (*onLock)(struct TriPointerLockControls* controls, void* user);
    void (*onUnlock)(struct TriPointerLockControls* controls, void* user);
    void (*onChange)(struct TriPointerLockControls* controls, void* user);
    void* user;
} TriPointerLockControls;
TriPointerLockControls* tri_pointer_lock_controls_new(void* camera);
TriVector3 tri_pointer_lock_controls_get_direction(const TriPointerLockControls* controls);
void tri_pointer_lock_controls_move_forward(TriPointerLockControls* controls, float distance);  /* parallel to the xz plane */
void tri_pointer_lock_controls_move_right(TriPointerLockControls* controls, float distance);
void tri_pointer_lock_controls_lock(TriPointerLockControls* controls);
void tri_pointer_lock_controls_unlock(TriPointerLockControls* controls);
void tri_pointer_lock_controls_dispose(TriPointerLockControls* controls);

typedef struct TriOrbitControls {
    TriCamera* object;
    TriVector3 target;
    bool  enabled;
    float minDistance, maxDistance;            /* default 0, Infinity */
    float minZoom, maxZoom;
    float minPolarAngle, maxPolarAngle;        /* default 0, PI */
    float minAzimuthAngle, maxAzimuthAngle;    /* default -Infinity, Infinity */
    bool  enableDamping;   float dampingFactor; /* default false, 0.05 */
    bool  enableZoom;      float zoomSpeed;     /* default true, 1 */
    bool  enableRotate;    float rotateSpeed;   /* default true, 1 */
    bool  enablePan;       float panSpeed;      /* default true, 1 */
    bool  screenSpacePanning;                   /* default true */
    bool  autoRotate;      float autoRotateSpeed; /* default false, 2 (30 s per orbit at 60 fps) */
    struct TriOrbitControlsState* _state;
} TriOrbitControls;

/* new OrbitControls(camera, renderer.domElement). Listens to window events. */
TriOrbitControls* tri_orbit_controls_new(void* camera);
/* controls.update(deltaSeconds). Pass 0 for three.js's default frame-based auto-rotate. */
bool tri_orbit_controls_update(TriOrbitControls* controls, float delta);
void tri_orbit_controls_dispose(TriOrbitControls* controls);

/* THREE.Timer: call update(time) once per frame with the animation loop's time (ms). */
typedef struct TriTimer {
    double previousTime, currentTime, startTime; /* ms */
    double delta, elapsed;                       /* ms */
    double timescale;
    bool   started;
} TriTimer;
TriTimer tri_timer(void);
void     tri_timer_update(TriTimer* timer, double timestampMs);
float    tri_timer_get_delta(const TriTimer* timer);   /* seconds */
float    tri_timer_get_elapsed(const TriTimer* timer); /* seconds */

/* ========================================================================== */
/*  Animation (AnimationMixer, AnimationAction, AnimationClip, KeyframeTrack)   */
/* ========================================================================== */

typedef enum TriInterpolation {
    TRI_INTERPOLATE_DISCRETE = 2300,
    TRI_INTERPOLATE_LINEAR   = 2301,
    TRI_INTERPOLATE_SMOOTH   = 2302,  /* not supported yet: falls back to linear */
} TriInterpolation;

typedef enum TriLoopMode { TRI_LOOP_ONCE = 2200, TRI_LOOP_REPEAT = 2201, TRI_LOOP_PING_PONG = 2202 } TriLoopMode;
typedef enum TriAnimationBlendMode { TRI_NORMAL_ANIMATION_BLEND_MODE = 2500, TRI_ADDITIVE_ANIMATION_BLEND_MODE = 2501 } TriAnimationBlendMode;

typedef enum TriKeyframeTrackType {
    TRI_NUMBER_KEYFRAME_TRACK,
    TRI_VECTOR_KEYFRAME_TRACK,
    TRI_QUATERNION_KEYFRAME_TRACK,
} TriKeyframeTrackType;

/* KeyframeTrack. name is "nodeName.property" (position, quaternion, scale). */
typedef struct TriKeyframeTrack {
    char                 name[128];
    TriKeyframeTrackType trackType;
    float*               times;       /* owned */
    float*               values;      /* owned, getValueSize() floats per time */
    int                  timeCount;
    int                  valueCount;
    TriInterpolation     interpolation;
    bool                 _gltfCubicSpline; /* glTF CUBICSPLINE (in-tangent, value, out-tangent) */
} TriKeyframeTrack;

/* new THREE.VectorKeyframeTrack(name, times, values, interpolation) and friends; arrays are copied.
   interpolation 0 = the default (linear). */
TriKeyframeTrack* tri_number_keyframe_track_new(const char* name, const float* times, int timeCount, const float* values, int valueCount, TriInterpolation interpolation);
TriKeyframeTrack* tri_vector_keyframe_track_new(const char* name, const float* times, int timeCount, const float* values, int valueCount, TriInterpolation interpolation);
TriKeyframeTrack* tri_quaternion_keyframe_track_new(const char* name, const float* times, int timeCount, const float* values, int valueCount, TriInterpolation interpolation);
int               tri_keyframe_track_get_value_size(const TriKeyframeTrack* track);
void              tri_keyframe_track_free(TriKeyframeTrack* track);
/* track.optimize(): drops keyframes equal to both neighbours (in place) */
TriKeyframeTrack* tri_keyframe_track_optimize(TriKeyframeTrack* track);

typedef struct TriAnimationClip {
    char                   name[64];
    double                 duration;
    TriKeyframeTrack**     tracks;
    int                    trackCount;
    TriAnimationBlendMode  blendMode;
    uint32_t               id;
} TriAnimationClip;

/* new THREE.AnimationClip(name, duration, tracks): takes ownership of the tracks (and copies the
   pointer array). duration < 0 = resetDuration(). */
TriAnimationClip* tri_animation_clip_new(const char* name, double duration, TriKeyframeTrack* const* tracks, int trackCount);
/* AnimationClip.findByName(clips, name) */
TriAnimationClip* tri_animation_clip_find_by_name(TriAnimationClip* const* clips, int count, const char* name);
void              tri_animation_clip_free(TriAnimationClip* clip);
/* clip.optimize(): optimizes every track; call before creating actions for the clip */
TriAnimationClip* tri_animation_clip_optimize(TriAnimationClip* clip);

typedef struct TriAnimationMixer TriAnimationMixer;

typedef struct TriAnimationAction {
    TriLoopMode           loop;              /* default TRI_LOOP_REPEAT */
    double                time;
    double                timeScale;         /* default 1 */
    double                weight;            /* default 1 */
    double                repetitions;       /* default INFINITY */
    bool                  paused;
    bool                  enabled;           /* default true */
    bool                  clampWhenFinished;
    bool                  zeroSlopeAtStart, zeroSlopeAtEnd;
    TriAnimationBlendMode blendMode;
    struct TriAnimationActionState* _state;
} TriAnimationAction;

/* mixer.addEventListener('loop' | 'finished', fn) */
typedef struct TriAnimationEvent {
    const char*          type;       /* "loop" or "finished" */
    TriAnimationAction*  action;
    double               loopDelta;  /* loop */
    int                  direction;  /* finished */
} TriAnimationEvent;
typedef void (*TriAnimationEventFn)(const TriAnimationEvent* event, void* user);

struct TriAnimationMixer {
    double time;
    double timeScale;   /* default 1 */
    struct TriAnimationMixerState* _state;
};

TriAnimationMixer*  tri_animation_mixer_new(void* root);
/* clipAction(clip, optionalRoot): optionalRoot NULL = the mixer's root */
TriAnimationAction* tri_animation_mixer_clip_action(TriAnimationMixer* mixer, TriAnimationClip* clip, void* optionalRoot);
TriAnimationAction* tri_animation_mixer_existing_action(TriAnimationMixer* mixer, TriAnimationClip* clip, void* optionalRoot);
void                tri_animation_mixer_update(TriAnimationMixer* mixer, double deltaTime);
void                tri_animation_mixer_set_time(TriAnimationMixer* mixer, double time);
void                tri_animation_mixer_stop_all_action(TriAnimationMixer* mixer);
void*               tri_animation_mixer_get_root(const TriAnimationMixer* mixer);
void                tri_animation_mixer_add_event_listener(TriAnimationMixer* mixer, const char* type, TriAnimationEventFn fn, void* user);
void                tri_animation_mixer_remove_event_listener(TriAnimationMixer* mixer, const char* type, TriAnimationEventFn fn, void* user);
/* frees the mixer and its actions (clips and the root are not freed) */
void                tri_animation_mixer_free(TriAnimationMixer* mixer);

TriAnimationAction* tri_animation_action_play(TriAnimationAction* action);
TriAnimationAction* tri_animation_action_stop(TriAnimationAction* action);
TriAnimationAction* tri_animation_action_reset(TriAnimationAction* action);
bool                tri_animation_action_is_running(const TriAnimationAction* action);
bool                tri_animation_action_is_scheduled(const TriAnimationAction* action);
TriAnimationAction* tri_animation_action_start_at(TriAnimationAction* action, double time);
TriAnimationAction* tri_animation_action_set_loop(TriAnimationAction* action, TriLoopMode mode, double repetitions);
TriAnimationAction* tri_animation_action_set_effective_weight(TriAnimationAction* action, double weight);
double              tri_animation_action_get_effective_weight(const TriAnimationAction* action);
TriAnimationAction* tri_animation_action_fade_in(TriAnimationAction* action, double duration);
TriAnimationAction* tri_animation_action_fade_out(TriAnimationAction* action, double duration);
TriAnimationAction* tri_animation_action_cross_fade_from(TriAnimationAction* action, TriAnimationAction* fadeOutAction, double duration, bool warp);
TriAnimationAction* tri_animation_action_cross_fade_to(TriAnimationAction* action, TriAnimationAction* fadeInAction, double duration, bool warp);
TriAnimationAction* tri_animation_action_stop_fading(TriAnimationAction* action);
TriAnimationAction* tri_animation_action_set_effective_time_scale(TriAnimationAction* action, double timeScale);
double              tri_animation_action_get_effective_time_scale(const TriAnimationAction* action);
TriAnimationAction* tri_animation_action_set_duration(TriAnimationAction* action, double duration);
TriAnimationAction* tri_animation_action_sync_with(TriAnimationAction* action, const TriAnimationAction* other);
TriAnimationAction* tri_animation_action_halt(TriAnimationAction* action, double duration);
TriAnimationAction* tri_animation_action_warp(TriAnimationAction* action, double startTimeScale, double endTimeScale, double duration);
TriAnimationAction* tri_animation_action_stop_warping(TriAnimationAction* action);
TriAnimationMixer*  tri_animation_action_get_mixer(const TriAnimationAction* action);
TriAnimationClip*   tri_animation_action_get_clip(const TriAnimationAction* action);
void*               tri_animation_action_get_root(const TriAnimationAction* action);

/* PropertyBinding.sanitizeNodeName(name): whitespace -> '_', drops [ ] . : / (in place) */
void tri_property_binding_sanitize_node_name(char* name);

/* GLTFLoader: .glb and .gltf (with external or embedded buffers and images), synchronous.
   Meshes get MeshStandardMaterial (MeshBasicMaterial for KHR_materials_unlit) set up like
   three.js's loader, including skins (SkinnedMesh, Bone, Skeleton) and animations. */
typedef struct TriGLTF {
    TriGroup*  scene;        /* gltf.scene (the default scene) */
    TriGroup** scenes;
    int        sceneCount;
    /* everything the loader created, freed by tri_gltf_dispose */
    TriBufferGeometry** _geometries; int _geometryCount;
    TriMaterial**       _materials;  int _materialCount;
    TriTexture**        _textures;   int _textureCount;
    TriAnimationClip**  animations;  int animationCount;   /* gltf.animations */
    TriSkeleton**       _skeletons;  int _skeletonCount;
    void**              _orphans;    int _orphanCount;      /* built nodes outside every scene */
} TriGLTF;
TriGLTF* tri_gltf_loader_load(const char* path);
/* Removes the scenes from their parents and frees them with every geometry, material and
   texture the loader made. */
void     tri_gltf_dispose(TriGLTF* gltf);

/* ShadowMapViewer (examples/jsm/utils/ShadowMapViewer.js): draws a light's shadow map as a
   HUD quad. position/size are in CSS pixels from the top-left corner. Call update() after
   changing them directly; the set functions update for you. The light name label is not drawn. */
typedef struct TriShadowMapViewer {
    bool enabled;                          /* default true */
    struct { float width, height; } size;  /* default 256 x 256 */
    struct { float x, y; } position;       /* default 10, 10 */
    struct TriShadowMapViewerState* _state;
} TriShadowMapViewer;
TriShadowMapViewer* tri_shadow_map_viewer_new(void* light);
void tri_shadow_map_viewer_set_size(TriShadowMapViewer* viewer, float width, float height);
void tri_shadow_map_viewer_set_position(TriShadowMapViewer* viewer, float x, float y);
void tri_shadow_map_viewer_update(TriShadowMapViewer* viewer);
void tri_shadow_map_viewer_update_for_window_resize(TriShadowMapViewer* viewer);
void tri_shadow_map_viewer_render(TriShadowMapViewer* viewer, TriRenderer* renderer);
void tri_shadow_map_viewer_dispose(TriShadowMapViewer* viewer);

/* PMREMGenerator: prefilters an environment map for MeshStandardMaterial. The renderer does
   this by itself for scene.environment and blurred backgrounds; use it directly to prefilter
   ahead of time. The result is a cube render target whose mip levels hold increasing roughness. */
typedef struct TriPMREMGenerator TriPMREMGenerator;
TriPMREMGenerator* tri_pmrem_generator_new(TriRenderer* renderer);
TriRenderTarget*   tri_pmrem_generator_from_equirectangular(TriPMREMGenerator* generator, TriTexture* equirectangular);
TriRenderTarget*   tri_pmrem_generator_from_cubemap(TriPMREMGenerator* generator, TriTexture* cubemap);
void               tri_pmrem_generator_dispose(TriPMREMGenerator* generator);

/* -------------------------------------------------------------------------- */
/*  Post-processing (examples/jsm/postprocessing)                              */
/* -------------------------------------------------------------------------- */

/* FullScreenQuad: one triangle covering the screen, drawn with any material. */
typedef struct TriFullScreenQuad {
    TriMesh* mesh;       /* set mesh->material to change the material (three.js: quad.material = m) */
} TriFullScreenQuad;
TriFullScreenQuad* tri_full_screen_quad_new(void* material);
void               tri_full_screen_quad_render(TriFullScreenQuad* quad, TriRenderer* renderer);
void               tri_full_screen_quad_dispose(TriFullScreenQuad* quad);  /* the material is not freed */

/* Pass: the base of every pass. A custom pass starts with TRI_PASS_FIELDS and points
   `methods` at its own render / setSize / dispose. */
struct TriPass;
typedef struct TriPassMethods {
    void (*render)(struct TriPass* pass, TriRenderer* renderer, TriRenderTarget* writeBuffer, TriRenderTarget* readBuffer,
                   double deltaTime, bool maskActive);
    void (*setSize)(struct TriPass* pass, int width, int height);     /* may be NULL */
    void (*dispose)(struct TriPass* pass);                            /* frees the pass; may be NULL */
} TriPassMethods;

#define TRI_PASS_FIELDS                                                    \
    bool                  enabled;         /* default true */              \
    bool                  needsSwap;       /* default true */              \
    bool                  clear;           /* default false */             \
    bool                  renderToScreen;  /* set by the composer */       \
    const TriPassMethods* methods

typedef struct TriPass { TRI_PASS_FIELDS; } TriPass;
void tri_pass_set_size(void* pass, int width, int height);
void tri_pass_render(void* pass, TriRenderer* renderer, TriRenderTarget* writeBuffer, TriRenderTarget* readBuffer, double deltaTime, bool maskActive);
void tri_pass_dispose(void* pass);   /* pass.dispose(), and frees the pass */

/* RenderPass(scene, camera): clearColor / clearAlpha apply when hasClearColor / clearAlpha >= 0. */
typedef struct TriRenderPass {
    TRI_PASS_FIELDS;
    void*    scene;
    void*    camera;
    bool     hasClearColor;
    TriColor clearColor;
    float    clearAlpha;     /* < 0 = null (default) */
    bool     clearDepth;     /* default false */
} TriRenderPass;
TriRenderPass* tri_render_pass_new(void* scene, void* camera);

/* ShaderPass(material, textureID = "tDiffuse"): the material is owned by the pass. */
typedef struct TriShaderPass {
    TRI_PASS_FIELDS;
    TriShaderMaterial* material;
    char               textureID[32];
    TriFullScreenQuad* _fsQuad;
} TriShaderPass;
TriShaderPass* tri_shader_pass_new(TriShaderMaterial* material, const char* textureID);
/* new ShaderMaterial(CopyShader) (uniforms tDiffuse, opacity = 1) */
TriShaderMaterial* tri_copy_shader_material_new(void);

/* UnrealBloomPass(resolution, strength, radius, threshold) */
typedef struct TriUnrealBloomPass {
    TRI_PASS_FIELDS;
    float      strength, radius, threshold;
    TriVector2 resolution;
    TriColor   clearColor;          /* black */
    TriVector3 bloomTintColors[5];  /* white */
    int        nMips;               /* 5 */
    struct TriUnrealBloomState* _state;
} TriUnrealBloomPass;
TriUnrealBloomPass* tri_unreal_bloom_pass_new(TriVector2 resolution, float strength, float radius, float threshold);

/* AutoExposurePass (trident addon, not in three.js): meters the HDR input on the GPU (average
   log2 luminance, center weighted), adapts over time like an eye, and scales the image so the
   adapted average lands on `key`. Put it before tone mapping: in tri_renderer_set_effects with
   outputBufferType HALF_FLOAT, or before an OutputPass in an EffectComposer. */
typedef struct TriAutoExposurePass {
    TRI_PASS_FIELDS;
    float key;           /* target average luminance (middle grey), default 0.18 */
    float compensation;  /* exposure compensation in EV (stops), default 0 */
    float minLuminance;  /* metered average is clamped to [min, max]: default 0.01 */
    float maxLuminance;  /* default 64 */
    float speedUp;       /* adaptation rate toward a brighter scene, 1/seconds, default 2.5 */
    float speedDown;     /* toward a darker scene, default 1 */
    float centerWeight;  /* 0 = average, 1 = strongly center weighted; default 0.5 */
    bool  reset;         /* set to jump straight to the metered exposure on the next frame */
    struct TriAutoExposureState* _state;
} TriAutoExposurePass;
TriAutoExposurePass* tri_auto_exposure_pass_new(void);
/* Meter and adapt only, for a custom final pass: returns a 1x1 float texture whose red channel
   is the adapted average log2 luminance (exposure = key * exp2(compensation - r)).
   deltaTime in seconds, or 0 to measure it. The renderer's target is restored. */
TriTexture* tri_auto_exposure_pass_meter(TriAutoExposurePass* pass, TriRenderer* renderer, TriTexture* input, double deltaTime);

/* OutputPass: tone mapping and output color space conversion of the renderer's settings. */
typedef struct TriOutputPass {
    TRI_PASS_FIELDS;
    TriShaderMaterial* material;
    TriFullScreenQuad* _fsQuad;
} TriOutputPass;
TriOutputPass* tri_output_pass_new(void);

/* EffectComposer(renderer, renderTarget): renderTarget NULL makes HalfFloat targets at the
   renderer's size times its pixel ratio. Passes are not owned (free them with tri_pass_dispose). */
typedef struct TriEffectComposer {
    TriRenderer*     renderer;
    TriRenderTarget* renderTarget1;
    TriRenderTarget* renderTarget2;
    TriRenderTarget* writeBuffer;
    TriRenderTarget* readBuffer;
    bool             renderToScreen;   /* default true */
    TriPass**        passes;
    int              passCount;
    int              _passCapacity;
    int              _width, _height;
    float            _pixelRatio;
    TriRenderTargetOptions _options;
} TriEffectComposer;
TriEffectComposer* tri_effect_composer_new(TriRenderer* renderer, TriRenderTarget* renderTarget);
void tri_effect_composer_add_pass(TriEffectComposer* composer, void* pass);
void tri_effect_composer_insert_pass(TriEffectComposer* composer, void* pass, int index);
void tri_effect_composer_remove_pass(TriEffectComposer* composer, void* pass);
bool tri_effect_composer_is_last_enabled_pass(const TriEffectComposer* composer, int passIndex);
void tri_effect_composer_swap_buffers(TriEffectComposer* composer);
/* composer.render(deltaTime): deltaTime (seconds) is handed to the passes */
void tri_effect_composer_render(TriEffectComposer* composer, double deltaTime);
void tri_effect_composer_set_size(TriEffectComposer* composer, int width, int height);
void tri_effect_composer_set_pixel_ratio(TriEffectComposer* composer, float pixelRatio);
void tri_effect_composer_dispose(TriEffectComposer* composer);

/* -------------------------------------------------------------------------- */
/*  GPUComputationRenderer (examples/jsm/misc)                                 */
/* -------------------------------------------------------------------------- */

/* Ping-pong render targets of sizeX x sizeY RGBA texels, one pair per variable, each
   updated by a fragment shader. Differences from three.js, because shaders are compiled
   ahead of time:
   - Write each compute program in a .glsl file for tools/compile_shader_material.py with
     `#include <gpucomputation_vertex>` as its @vertex body.
   - three.js adds `#define resolution vec2( sizeX, sizeY )` at runtime. Either write that
     #define in the shader yourself, or declare `uniform vec2 resolution;`, which
     createShaderMaterial sets.
   - three.js prepends `uniform sampler2D <dependency>;` for every dependency; declare
     those samplers in the shader yourself.
   variable.material.uniforms.x.value = v   ->   tri_shader_material_set_float(variable->material, "x", v) */
#define TRI_GPU_COMPUTATION_MAX_DEPENDENCIES 8

typedef struct TriGPUComputationVariable {
    char                 name[64];
    TriTexture*          initialValueTexture;
    TriShaderMaterial*   material;
    struct TriGPUComputationVariable* dependencies[TRI_GPU_COMPUTATION_MAX_DEPENDENCIES];
    int                  dependencyCount;   /* -1 = null (none set) */
    TriRenderTarget*     renderTargets[2];
    TriWrapping          wrapS, wrapT;          /* 0 = ClampToEdge */
    TriTextureFilter     minFilter, magFilter;  /* default Nearest */
} TriGPUComputationVariable;

typedef struct TriGPUComputationRenderer {
    TriGPUComputationVariable** variables;
    int                  variableCount;
    int                  currentTextureIndex;
    int                  sizeX, sizeY;
    TriRenderer*         _renderer;
    TriTextureDataType   _dataType;            /* default FLOAT */
    TriShaderMaterial*   _passThruShader;
    TriFullScreenQuad*   _quad;
} TriGPUComputationRenderer;

TriGPUComputationRenderer* tri_gpu_computation_renderer_new(int sizeX, int sizeY, TriRenderer* renderer);
void tri_gpu_computation_renderer_set_data_type(TriGPUComputationRenderer* gpu, TriTextureDataType type);
/* The renderer takes ownership of initialValueTexture and frees it in dispose, like three.js. */
TriGPUComputationVariable* tri_gpu_computation_renderer_add_variable(TriGPUComputationRenderer* gpu, const char* variableName,
                                                                     const TriShaderSource* computeFragmentShader,
                                                                     TriTexture* initialValueTexture);
void tri_gpu_computation_renderer_set_variable_dependencies(TriGPUComputationRenderer* gpu, TriGPUComputationVariable* variable,
                                                            TriGPUComputationVariable** dependencies, int count);
/* Returns NULL on success, or an error message. */
const char* tri_gpu_computation_renderer_init(TriGPUComputationRenderer* gpu);
void tri_gpu_computation_renderer_compute(TriGPUComputationRenderer* gpu);
TriRenderTarget* tri_gpu_computation_renderer_get_current_render_target(const TriGPUComputationRenderer* gpu, const TriGPUComputationVariable* variable);
TriRenderTarget* tri_gpu_computation_renderer_get_alternate_render_target(const TriGPUComputationRenderer* gpu, const TriGPUComputationVariable* variable);
void tri_gpu_computation_renderer_dispose(TriGPUComputationRenderer* gpu);  /* also frees gpu */
/* Lower-level helpers, as in three.js */
void tri_gpu_computation_renderer_add_resolution_define(TriGPUComputationRenderer* gpu, TriShaderMaterial* material);
TriShaderMaterial* tri_gpu_computation_renderer_create_shader_material(TriGPUComputationRenderer* gpu, const TriShaderSource* computeFragmentShader);
/* sizes of 0 mean sizeX / sizeY; wrap / filter of 0 mean ClampToEdge / Nearest */
TriRenderTarget* tri_gpu_computation_renderer_create_render_target(TriGPUComputationRenderer* gpu, int sizeXTexture, int sizeYTexture,
                                                                   TriWrapping wrapS, TriWrapping wrapT,
                                                                   TriTextureFilter minFilter, TriTextureFilter magFilter);
/* A zeroed sizeX x sizeY RGBA FLOAT DataTexture; fill texture->image.data (float*). */
TriTexture* tri_gpu_computation_renderer_create_texture(TriGPUComputationRenderer* gpu);
void tri_gpu_computation_renderer_render_texture(TriGPUComputationRenderer* gpu, TriTexture* input, TriRenderTarget* output);
void tri_gpu_computation_renderer_do_render_target(TriGPUComputationRenderer* gpu, TriShaderMaterial* material, TriRenderTarget* output);

/* Stats (stats.js): shows FPS in the page (web) or the window title (desktop). */
typedef struct TriStats TriStats;
TriStats* tri_stats_new(void);
void      tri_stats_update(TriStats* stats);


#ifdef __cplusplus
}
#endif

#endif /* TRIDENT_H */
