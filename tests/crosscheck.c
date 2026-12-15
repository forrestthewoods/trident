/*
    crosscheck.c -- prints the results of many trident math / scene-graph /
    geometry operations as JSON. tests/crosscheck.mjs runs the exact same
    operations with the real three.js and compares every number.

    Keep the two files in sync: each check has the same name in both.
*/
#include "trident.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>

static int first = 1;

static void begin(const char* name) {
    printf("%s\n  \"%s\": [", first ? "{" : ",", name);
    first = 0;
}
static void num(float v, int* n) { printf("%s%.9g", (*n)++ ? ", " : "", (double)v); }
static void end(void) { printf("]"); }

static void out_floats(const char* name, const float* v, int count) {
    int n = 0;
    begin(name);
    for (int i = 0; i < count; i++) num(v[i], &n);
    end();
}
static void out_mat4(const char* name, const TriMatrix4* m) { out_floats(name, m->elements, 16); }
static void out_vec3(const char* name, TriVector3 v) { float f[3] = { v.x, v.y, v.z }; out_floats(name, f, 3); }
static void out_quat(const char* name, TriQuaternion q) { float f[4] = { q.x, q.y, q.z, q.w }; out_floats(name, f, 4); }
static void out_euler(const char* name, TriEuler e) { float f[3] = { e.x, e.y, e.z }; out_floats(name, f, 3); }
static void out_color(const char* name, TriColor c) { float f[3] = { c.r, c.g, c.b }; out_floats(name, f, 3); }

static void out_attr(const char* name, const TriBufferAttribute* a) {
    int n = 0;
    begin(name);
    if (!a) { end(); return; }
    for (int i = 0; i < a->count * a->itemSize; i++) {
        float v = a->arrayType == TRI_FLOAT32 ? ((const float*)a->array)[i]
                : a->arrayType == TRI_UINT16 ? (float)((const uint16_t*)a->array)[i]
                : (float)((const uint32_t*)a->array)[i];
        num(v, &n);
    }
    end();
}

static void out_geometry(const char* name, const TriBufferGeometry* g) {
    char key[128];
    const char* attrs[] = { "position", "normal", "uv" };
    for (int i = 0; i < 3; i++) {
        snprintf(key, sizeof(key), "%s.%s", name, attrs[i]);
        out_attr(key, tri_buffer_geometry_get_attribute(g, attrs[i]));
    }
    snprintf(key, sizeof(key), "%s.index", name);
    out_attr(key, g->index);
    int n = 0;
    snprintf(key, sizeof(key), "%s.groups", name);
    begin(key);
    for (int i = 0; i < g->groupCount; i++) {
        num((float)g->groups[i].start, &n);
        num((float)g->groups[i].count, &n);
        num((float)g->groups[i].materialIndex, &n);
    }
    end();
}

static void crosscheck_count_event(const TriAnimationEvent* e, void* user) {
    (void)e;
    *(int*)user += 1;
}

int main(void) {
    const char* orders[] = { "XYZ", "YXZ", "ZXY", "ZYX", "YZX", "XZY" };
    char key[128];

    /* Euler <-> Quaternion for every order */
    for (int o = 0; o < 6; o++) {
        TriEuler e = tri_euler(0.3f, -1.2f, 2.1f, (TriEulerOrder)o);
        TriQuaternion q = tri_quat_set_from_euler(e);
        snprintf(key, sizeof(key), "quat_from_euler_%s", orders[o]);
        out_quat(key, q);
        TriQuaternion q2 = tri_quat_normalize((TriQuaternion){ 0.1f, 0.7f, -0.3f, 0.5f });
        snprintf(key, sizeof(key), "euler_from_quat_%s", orders[o]);
        out_euler(key, tri_euler_set_from_quaternion(q2, (TriEulerOrder)o));
    }

    /* Matrix4 */
    TriQuaternion q = tri_quat_set_from_axis_angle(tri_vec3_normalize(tri_vec3(1, 2, 3)), 0.8f);
    TriMatrix4 m = tri_mat4_compose(tri_vec3(1, -2, 3), q, tri_vec3(2, 0.5f, 1.5f));
    out_mat4("mat4_compose", &m);
    TriMatrix4 inv = tri_mat4_invert(&m);
    out_mat4("mat4_invert", &inv);
    float det = tri_mat4_determinant(&m);
    out_floats("mat4_determinant", &det, 1);
    TriVector3 dp, ds;
    TriQuaternion dq;
    tri_mat4_decompose(&m, &dp, &dq, &ds);
    out_vec3("mat4_decompose_position", dp);
    out_quat("mat4_decompose_quaternion", dq);
    out_vec3("mat4_decompose_scale", ds);
    TriMatrix4 rx = tri_mat4_make_rotation_x(0.4f), ry = tri_mat4_make_rotation_y(-0.9f);
    TriMatrix4 mul = tri_mat4_multiply(&rx, &ry);
    out_mat4("mat4_multiply", &mul);
    TriMatrix4 la = tri_mat4_look_at(tri_vec3(1, 2, 3), tri_vec3(-1, 0.5f, 0), tri_vec3(0, 1, 0));
    out_mat4("mat4_look_at", &la);
    TriMatrix4 axis = tri_mat4_make_rotation_axis(tri_vec3_normalize(tri_vec3(-1, 1, 0.5f)), 1.1f);
    out_mat4("mat4_rotation_axis", &axis);
    out_vec3("vec3_apply_matrix4", tri_vec3_apply_matrix4(tri_vec3(0.5f, -1, 2), &m));
    out_vec3("vec3_apply_quaternion", tri_vec3_apply_quaternion(tri_vec3(0.5f, -1, 2), q));
    TriMatrix3 nm = tri_mat3_get_normal_matrix(&m);
    out_floats("mat3_normal_matrix", nm.elements, 9);
    TriQuaternion qa = tri_quat_set_from_euler(tri_euler(0.1f, 0.2f, 0.3f, TRI_EULER_XYZ));
    TriQuaternion qb = tri_quat_set_from_euler(tri_euler(-1.0f, 2.0f, 0.5f, TRI_EULER_XYZ));
    out_quat("quat_slerp", tri_quat_slerp(qa, qb, 0.35f));
    out_quat("quat_multiply", tri_quat_multiply(qa, qb));
    out_quat("quat_from_rotation_matrix", tri_quat_set_from_rotation_matrix(&axis));

    /* Cameras */
    TriPerspectiveCamera* pc = tri_perspective_camera_new(75, 1.6f, 0.1f, 1000);
    out_mat4("perspective_projection", &pc->projectionMatrix);
    pc->zoom = 2;
    pc->fov = 40;
    tri_camera_update_projection_matrix(pc);
    out_mat4("perspective_projection_zoom", &pc->projectionMatrix);
    TriOrthographicCamera* oc = tri_orthographic_camera_new(-4, 4, 3, -3, 0.5f, 50);
    out_mat4("orthographic_projection", &oc->projectionMatrix);

    /* Scene graph */
    TriScene* scene = tri_scene_new();
    TriGroup* parent = tri_group_new();
    parent->position = tri_vec3(1, 2, 3);
    parent->rotation = tri_euler(0.2f, 0.4f, -0.6f, TRI_EULER_XYZ);
    parent->scale = tri_vec3(1, 2, 0.5f);
    tri_object3d_add(scene, parent);
    TriObject3D* child = tri_object3d_new();
    child->position = tri_vec3(-1, 0.5f, 2);
    child->rotation = tri_euler(1.0f, -0.3f, 0.25f, TRI_EULER_YXZ);
    tri_object3d_add(parent, child);
    tri_object3d_update_matrix_world(scene, false);
    out_mat4("child_matrix_world", &child->matrixWorld);
    out_vec3("child_world_position", tri_object3d_get_world_position(child));
    out_vec3("child_world_direction", tri_object3d_get_world_direction(child));

    /* quaternion set directly wins over rotation (lazy sync) */
    TriObject3D* qobj = tri_object3d_new();
    qobj->quaternion = tri_quat_set_from_axis_angle(tri_vec3(0, 1, 0), 0.7f);
    tri_object3d_update_matrix(qobj);
    out_mat4("quaternion_set_matrix", &qobj->matrix);
    out_euler("quaternion_set_rotation", qobj->rotation);

    /* lookAt for a camera and for a regular object inside a rotated parent */
    TriPerspectiveCamera* cam = tri_perspective_camera_new(50, 1, 0.1f, 100);
    cam->position = tri_vec3(3, 4, 5);
    tri_object3d_look_at(cam, 0, 1, 0);
    out_quat("camera_look_at_quaternion", cam->quaternion);
    tri_object3d_update_matrix_world(cam, false);
    out_mat4("camera_matrix_world_inverse", &cam->matrixWorldInverse);
    out_vec3("camera_world_direction", tri_object3d_get_world_direction(cam));
    TriObject3D* looker = tri_object3d_new();
    looker->position = tri_vec3(0.5f, 0, 1);
    tri_object3d_add(parent, looker);
    tri_object3d_look_at(looker, 2, -1, 4);
    out_quat("object_look_at_in_parent", looker->quaternion);

    TriObject3D* rot = tri_object3d_new();
    tri_object3d_rotate_x(rot, 0.5f);
    tri_object3d_rotate_y(rot, -0.25f);
    tri_object3d_translate_on_axis(rot, tri_vec3(0, 0, 1), 2);
    out_quat("rotate_xy_quaternion", rot->quaternion);
    out_euler("rotate_xy_rotation", rot->rotation);
    out_vec3("translate_on_axis", rot->position);

    TriDirectionalLight* dl = tri_directional_light_new(0xffffff, 1);
    out_vec3("directional_light_default_position", dl->position);

    /* Geometry */
    TriBufferGeometry* box = tri_box_geometry_new(1, 2, 3, 2, 3, 4);
    out_geometry("box", box);
    TriBufferGeometry* sphere = tri_sphere_geometry_new(1.5f, 8, 6, 0, 2 * TRI_PI, 0, TRI_PI);
    out_geometry("sphere", sphere);
    TriBufferGeometry* partial = tri_sphere_geometry_new(1, 5, 4, 0.3f, 4.0f, 0.5f, 1.5f);
    out_geometry("sphere_partial", partial);
    TriBufferGeometry* plane = tri_plane_geometry_new(2, 3, 2, 3);
    out_geometry("plane", plane);

    /* computeVertexNormals on an indexed custom geometry */
    float verts[] = { 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 1 };
    uint32_t idx[] = { 0, 1, 2, 0, 3, 1, 0, 2, 3, 1, 4, 2 };
    TriBufferGeometry* custom = tri_buffer_geometry_new();
    tri_buffer_geometry_set_attribute(custom, "position", tri_buffer_attribute_new(verts, 5, 3));
    tri_buffer_geometry_set_index(custom, tri_index_attribute_new(idx, 12));
    tri_buffer_geometry_compute_vertex_normals(custom);
    out_attr("compute_vertex_normals", tri_buffer_geometry_get_attribute(custom, "normal"));

    /* Color */
    out_color("color_hex", tri_color_hex(0x3a7fd5));
    out_color("color_hex_dark", tri_color_hex(0x020304));
    out_color("color_hsl", tri_color_hsl(0.61f, 0.7f, 0.45f));
    float hex = (float)tri_color_get_hex(tri_color_hex(0x3a7fd5));
    out_floats("color_get_hex", &hex, 1);

    /* Random numbers (Math.random replaced by the same sfc32 generator in JS) */
    tri_math_random_seed(7);
    float rnd[8];
    for (int i = 0; i < 5; i++) rnd[i] = (float)tri_math_random();
    rnd[5] = tri_rand_float(-3, 5);
    rnd[6] = tri_rand_float_spread(10);
    rnd[7] = (float)tri_rand_int(1, 6);
    out_floats("random_sequence", rnd, 8);
    out_quat("quaternion_random", tri_quat_random());

    /* More geometries */
    TriBufferGeometry* knot = tri_torus_knot_geometry_new(10, 3, 64, 8, 2, 3);
    out_geometry("torus_knot", knot);
    TriBufferGeometry* torus = tri_torus_geometry_new(2, 0.5f, 6, 10, 5.0f);
    out_geometry("torus", torus);
    out_geometry("cylinder", tri_cylinder_geometry_new(0.5f, 1.25f, 2, 7, 3, false, 0, 2 * TRI_PI));
    out_geometry("cylinder_partial", tri_cylinder_geometry_new(1, 0.75f, 1.5f, 5, 2, false, 0.5f, 2.5f));
    out_geometry("cylinder_open", tri_cylinder_geometry_new(1, 1, 1, 6, 1, true, 0, 2 * TRI_PI));
    out_geometry("cone", tri_cone_geometry_new(1.5f, 2.5f, 9, 2, false, 0, 2 * TRI_PI));
    out_geometry("circle", tri_circle_geometry_new(2, 10, 0.25f, 4.5f));
    out_geometry("ring", tri_ring_geometry_new(0.5f, 1.75f, 9, 3, 0, 2 * TRI_PI));
    {
        TriVector2 pts[5] = { { 0, -1 }, { 0.75f, -0.5f }, { 1, 0.25f }, { 0.5f, 1 }, { 0.25f, 1.5f } };
        out_geometry("lathe", tri_lathe_geometry_new(pts, 5, 11, 0.25f, 5.5f));
        out_geometry("lathe_default", tri_lathe_geometry_new(NULL, 0, 12, 0, 2 * TRI_PI));
    }
    out_geometry("capsule", tri_capsule_geometry_new(0.5f, 1.5f, 4, 8, 2));
    out_geometry("icosahedron0", tri_icosahedron_geometry_new(1.5f, 0));
    out_geometry("icosahedron5", tri_icosahedron_geometry_new(0.2f, 5));
    out_geometry("octahedron2", tri_octahedron_geometry_new(1, 2));
    out_geometry("tetrahedron1", tri_tetrahedron_geometry_new(2, 1));
    out_geometry("dodecahedron0", tri_dodecahedron_geometry_new(1, 0));
    out_geometry("dodecahedron1", tri_dodecahedron_geometry_new(0.5f, 1));
    out_geometry("rounded_box", tri_rounded_box_geometry_new(2, 1.5f, 1, 2, 0.25f));
    out_geometry("rounded_box_big_radius", tri_rounded_box_geometry_new(1, 3, 2, 3, 2));
    {
        /* Shape with a hole, curves of every kind */
        TriShape* shape = tri_shape_new();
        tri_path_move_to(shape, 0, 0);
        tri_path_line_to(shape, 4, 0);
        tri_path_quadratic_curve_to(shape, 5, 1, 4, 2);
        tri_path_bezier_curve_to(shape, 3.5, 3, 2, 3.5, 1.5, 3);
        TriVector2 sp[2] = { { 0.75f, 2.5f }, { 0.25f, 1.5f } };
        tri_path_spline_thru(shape, sp, 2);
        tri_path_line_to(shape, 0, 0);
        TriPath* hole = tri_path_new();
        tri_path_absarc(hole, 2, 1.25, 0.5, 0, 2 * 3.141592653589793, true);
        tri_shape_add_hole(shape, hole);
        TriPath* hole2 = tri_path_new();
        tri_path_absellipse(hole2, 3.25, 1, 0.25, 0.5, 0, 2 * 3.141592653589793, false, 0.3);
        tri_shape_add_hole(shape, hole2);
        TriVector2* pts = NULL;
        int n = tri_path_get_points(shape, 6, &pts);
        out_floats("shape_points", (float*)pts, n * 2);
        free(pts);
        n = tri_path_get_spaced_points(shape, 17, &pts);
        out_floats("shape_spaced_points", (float*)pts, n * 2);
        free(pts);
        float len = (float)tri_path_get_length(shape);
        out_floats("shape_length", &len, 1);
        out_geometry("shape_geometry", tri_shape_geometry_new(shape, 6));
        out_geometry("shape_geometry_default", tri_shape_geometry_new(NULL, 12));
        TriExtrudeGeometryOptions eo = tri_extrude_geometry_options();
        eo.curveSegments = 5;
        eo.steps = 2;
        eo.depth = 1.5;
        eo.bevelSegments = 2;
        eo.bevelThickness = 0.25;
        eo.bevelSize = 0.125;
        out_geometry("extrude_bevel", tri_extrude_geometry_new(shape, &eo));
        eo.bevelEnabled = false;
        out_geometry("extrude_flat", tri_extrude_geometry_new(shape, &eo));
        out_geometry("extrude_default", tri_extrude_geometry_new(NULL, NULL));
        /* a big polygon (> 80 points) takes earcut's z-order path */
        TriShape* star = tri_shape_new();
        for (int i = 0; i < 120; i++) {
            double a = i / 120.0 * 2 * 3.141592653589793, r = (i % 2) ? 1.0 : 2.0 + 0.25 * sin(a * 7);
            if (i == 0) tri_path_move_to(star, r * cos(a), r * sin(a));
            else tri_path_line_to(star, r * cos(a), r * sin(a));
        }
        TriPath* sh = tri_path_new();
        tri_path_absarc(sh, 0.1, 0.05, 0.4, 0, 2 * 3.141592653589793, false);
        tri_shape_add_hole(star, sh);
        out_geometry("shape_star", tri_shape_geometry_new(star, 12));
        TriShape* multi[2] = { star, shape };
        out_geometry("shape_multi", tri_shape_geometry_new_multi(multi, 2, 4));
        tri_path_dispose(shape);
        tri_path_dispose(star);
    }
    {
        /* Octree + Capsule (games_fps style) */
        TriGroup* world = tri_group_new();
        TriMesh* floor = tri_mesh_new(tri_box_geometry_new(20, 1, 20, 1, 1, 1), NULL);
        floor->position = tri_vec3(0, -0.5f, 0);
        tri_object3d_add(world, floor);
        TriMesh* ramp = tri_mesh_new(tri_box_geometry_new(4, 0.5f, 6, 2, 1, 3), NULL);
        ramp->position = tri_vec3(3, 0.5f, -2);
        ramp->rotation.x = 0.4f;
        tri_object3d_add(world, ramp);
        TriMesh* ball = tri_mesh_new(tri_icosahedron_geometry_new(1.5f, 2), NULL);
        ball->position = tri_vec3(-3, 1, 1);
        tri_object3d_add(world, ball);
        TriOctree* octree = tri_octree_new();
        tri_octree_from_graph_node(octree, world);
        float ob[6] = { octree->box.min.x, octree->box.min.y, octree->box.min.z, octree->box.max.x, octree->box.max.y, octree->box.max.z };
        out_floats("octree_box", ob, 6);
        float res[64]; int n = 0;
        TriCapsule caps[4] = { tri_capsule(tri_vec3(0, 0.2f, 0), tri_vec3(0, 1, 0), 0.35f),
                               tri_capsule(tri_vec3(3.3f, 0.6f, -1.7f), tri_vec3(3.3f, 1.5f, -1.7f), 0.35f),
                               tri_capsule(tri_vec3(-1.6f, 0.5f, 1), tri_vec3(-1.6f, 1.4f, 1), 0.35f),
                               tri_capsule(tri_vec3(5, 5, 5), tri_vec3(5, 6, 5), 0.35f) };
        for (int i = 0; i < 4; i++) {
            TriOctreeResult r = tri_octree_capsule_intersect(octree, caps[i]);
            res[n++] = r.hit; res[n++] = r.hit ? r.normal.x : 0; res[n++] = r.hit ? r.normal.y : 0; res[n++] = r.hit ? r.normal.z : 0; res[n++] = r.hit ? r.depth : 0;
        }
        TriSphere sph[3] = { tri_sphere(tri_vec3(-3, 2.4f, 1), 0.2f), tri_sphere(tri_vec3(1, 0.1f, 1), 0.2f), tri_sphere(tri_vec3(0, 3, 0), 0.2f) };
        for (int i = 0; i < 3; i++) {
            TriOctreeResult r = tri_octree_sphere_intersect(octree, sph[i]);
            res[n++] = r.hit; res[n++] = r.hit ? r.normal.x : 0; res[n++] = r.hit ? r.normal.y : 0; res[n++] = r.hit ? r.normal.z : 0; res[n++] = r.hit ? r.depth : 0;
        }
        TriBox3 bx = { tri_vec3(-0.5f, -0.2f, -0.5f), tri_vec3(0.5f, 0.8f, 0.5f) };
        TriOctreeResult br = tri_octree_box_intersect(octree, bx);
        res[n++] = br.hit; res[n++] = br.normal.x; res[n++] = br.normal.y; res[n++] = br.normal.z; res[n++] = br.depth;
        TriOctreeRayResult rr = tri_octree_ray_intersect(octree, tri_vec3(-3, 10, 1.2f), tri_vec3(0, -1, 0));
        res[n++] = rr.hit; res[n++] = rr.distance; res[n++] = rr.position.x; res[n++] = rr.position.y; res[n++] = rr.position.z;
        out_floats("octree_queries", res, n);
        tri_octree_dispose(octree);
    }
    TriBufferGeometry* moved = tri_box_geometry_new(1, 1, 1, 1, 1, 1);
    tri_buffer_geometry_rotate_x(moved, 0.4f);
    tri_buffer_geometry_scale(moved, 2, 1, 0.5f);
    tri_buffer_geometry_translate(moved, 3, -1, 2);
    tri_buffer_geometry_center(moved);
    out_attr("geometry_transforms.position", tri_buffer_geometry_get_attribute(moved, "position"));
    out_attr("geometry_transforms.normal", tri_buffer_geometry_get_attribute(moved, "normal"));

    /* BufferGeometryLoader */
    TriBufferGeometry* suzanne = tri_buffer_geometry_loader_load("assets/models/json/suzanne_buffergeometry.json");
    if (suzanne) {
        out_attr("loader_suzanne.position", tri_buffer_geometry_get_attribute(suzanne, "position"));
        out_attr("loader_suzanne.index", suzanne->index);
        tri_buffer_geometry_compute_vertex_normals(suzanne);
        out_attr("loader_suzanne.normal", tri_buffer_geometry_get_attribute(suzanne, "normal"));
    }

    /* InstancedMesh and object.applyMatrix4 */
    TriInstancedMesh* inst = tri_instanced_mesh_new(knot, NULL, 3);
    TriMatrix4 im = tri_mat4_compose(tri_vec3(1, 2, 3), tri_quat_set_from_euler(tri_euler(0.1f, 0.2f, 0.3f, TRI_EULER_XYZ)), tri_vec3(2, 2, 2));
    tri_instanced_mesh_set_matrix_at(inst, 1, &im);
    tri_instanced_mesh_set_color_at(inst, 2, tri_color_hex(0x336699));
    out_attr("instanced_matrix", inst->instanceMatrix);
    out_attr("instanced_color", inst->instanceColor);
    TriObject3D* applied = tri_object3d_new();
    applied->position = tri_vec3(1, 0, 0);
    tri_object3d_apply_matrix4(applied, &im);
    out_vec3("apply_matrix4_position", applied->position);
    out_quat("apply_matrix4_quaternion", applied->quaternion);
    out_vec3("apply_matrix4_scale", applied->scale);

    /* SpotLight defaults */
    TriSpotLight* spot = tri_spot_light_new(0xffffff, 2, 0, TRI_PI / 3, 0, 2);
    float spotDefaults[6] = { spot->position.x, spot->position.y, spot->position.z, spot->shadow->mapSize.x, spot->shadow->camera->objectType == TRI_PERSPECTIVE_CAMERA ? ((TriPerspectiveCamera*)spot->shadow->camera)->fov : 0, spot->shadow->bias };
    out_floats("spot_light_defaults", spotDefaults, 6);

    /* CameraHelper of an orthographic and a perspective shadow camera, and THREE.Timer */
    TriDirectionalLight* hdl = tri_directional_light_new(0xffffff, 3);
    TriOrthographicCamera* hoc = (TriOrthographicCamera*)hdl->shadow->camera;
    hoc->near = 1; hoc->far = 10; hoc->left = -15; hoc->right = 15; hoc->top = 15; hoc->bottom = -15;
    tri_camera_update_projection_matrix(hoc);
    TriCameraHelper* ho = tri_camera_helper_new(hoc);
    TriBufferAttribute* hop = tri_buffer_geometry_get_attribute(ho->geometry, "position");
    TriBufferAttribute* hoc2 = tri_buffer_geometry_get_attribute(ho->geometry, "color");
    out_floats("camera_helper_ortho_position", (float*)hop->array, hop->count * 3);
    out_floats("camera_helper_color", (float*)hoc2->array, hoc2->count * 3);
    TriPerspectiveCamera* hpc = tri_perspective_camera_new(36, 1, 8, 30);
    TriCameraHelper* hp = tri_camera_helper_new(hpc);
    TriBufferAttribute* hpp = tri_buffer_geometry_get_attribute(hp->geometry, "position");
    out_floats("camera_helper_persp_position", (float*)hpp->array, hpp->count * 3);
    TriTimer timer = tri_timer();
    float timerOut[6];
    tri_timer_update(&timer, 16.6667); timerOut[0] = tri_timer_get_delta(&timer); timerOut[1] = tri_timer_get_elapsed(&timer);
    tri_timer_update(&timer, 50); timerOut[2] = tri_timer_get_delta(&timer); timerOut[3] = tri_timer_get_elapsed(&timer);
    tri_timer_update(&timer, 1000); timerOut[4] = tri_timer_get_delta(&timer); timerOut[5] = tri_timer_get_elapsed(&timer);
    out_floats("timer", timerOut, 6);

    /* Box3.setFromObject over a rotated, scaled hierarchy, and applyMatrix4 */
    TriGroup* bg = tri_group_new();
    bg->position = tri_vec3(1, -2, 0.5f); bg->rotation = tri_euler(0.3f, 0.7f, -0.2f, TRI_EULER_XYZ); bg->scale = tri_vec3(2, 1, 0.5f);
    TriMesh* bm1 = tri_mesh_new(tri_box_geometry_new(1, 2, 3, 1, 1, 1), NULL);
    bm1->position = tri_vec3(0.5f, 0, -1); bm1->rotation = tri_euler(0, 0.4f, 0, TRI_EULER_XYZ);
    TriMesh* bm2 = tri_mesh_new(tri_sphere_geometry_new(0.75f, 8, 6, 0, TRI_PI * 2, 0, TRI_PI), NULL);
    bm2->position = tri_vec3(-2, 1, 0);
    tri_object3d_add(bg, bm1); tri_object3d_add(bg, bm2);
    TriBox3 bb = tri_box3_set_from_object(bg);
    TriVector3 bsize = tri_box3_get_size(bb), bcenter = tri_box3_get_center(bb);
    TriMatrix4 bmat = tri_mat4_make_rotation_y(0.9f); bmat.elements[12] = 3;
    TriBox3 bb2 = tri_box3_apply_matrix4(bb, &bmat);
    float box3Out[18] = { bb.min.x, bb.min.y, bb.min.z, bb.max.x, bb.max.y, bb.max.z, bsize.x, bsize.y, bsize.z,
                          bcenter.x, bcenter.y, bcenter.z, bb2.min.x, bb2.min.y, bb2.min.z, bb2.max.x, bb2.max.y, bb2.max.z };
    out_floats("box3_set_from_object", box3Out, 18);
    tri_object3d_free(bg);

    /* AnimationMixer: weighted blend, crossFadeTo with warp, loop events, LoopOnce + clamp */
    {
        TriGroup* aroot = tri_group_new();
        TriObject3D* anode = tri_object3d_new(); tri_object3d_set_name(anode, "a");
        TriBone* bnode = tri_bone_new(); tri_object3d_set_name(bnode, "b");
        tri_object3d_add(aroot, anode); tri_object3d_add(anode, bnode);
        const float t3[3] = { 0, 0.5f, 1 }, t2[2] = { 0, 1 }, t4[4] = { 0, 0.2f, 0.5f, 0.8f };
        const float wp[9] = { 0, 0, 0, 1, 2, 0, 2, 0, -1 };
        const float wq[8] = { 0, 0, 0, 1, 0, 0.7071068f, 0, 0.7071068f };
        const float ws[9] = { 1, 1, 1, 2, 2, 2, 1, 3, 1 };
        const float rp[12] = { 5, 0, 0, 4, 1, 0, 3, 0, 1, 5, 0, 0 };
        const float rq[8] = { 0.7071068f, 0, 0, 0.7071068f, 0, 0, 0.7071068f, 0.7071068f };
        const float op[6] = { 0, 3, 0, 0, 5, 0 };
        TriKeyframeTrack* wt[3] = {
            tri_vector_keyframe_track_new("a.position", t3, 3, wp, 9, 0),
            tri_quaternion_keyframe_track_new("a.quaternion", t2, 2, wq, 8, 0),
            tri_vector_keyframe_track_new("b.scale", t3, 3, ws, 9, TRI_INTERPOLATE_DISCRETE) };
        TriKeyframeTrack* rt[2] = {
            tri_vector_keyframe_track_new("a.position", t4, 4, rp, 12, 0),
            tri_quaternion_keyframe_track_new("a.quaternion", t2, 2, rq, 8, 0) };
        TriKeyframeTrack* ot[1] = { tri_vector_keyframe_track_new("b.position", t2, 2, op, 6, 0) };
        TriAnimationClip* walk = tri_animation_clip_new("walk", -1, wt, 3);
        TriAnimationClip* run = tri_animation_clip_new("run", -1, rt, 2);
        TriAnimationClip* once = tri_animation_clip_new("once", -1, ot, 1);
        TriAnimationMixer* amixer = tri_animation_mixer_new(aroot);
        TriAnimationAction* wa = tri_animation_mixer_clip_action(amixer, walk, NULL);
        TriAnimationAction* ra = tri_animation_mixer_clip_action(amixer, run, NULL);
        TriAnimationAction* oa = tri_animation_mixer_clip_action(amixer, once, NULL);
        tri_animation_action_set_effective_weight(wa, 0.75);
        tri_animation_action_set_effective_weight(ra, 0.25);
        tri_animation_action_play(wa); tri_animation_action_play(ra);
        tri_animation_action_set_loop(oa, TRI_LOOP_ONCE, 1); oa->clampWhenFinished = true;
        tri_animation_action_play(oa);
        static int loops; loops = 0;
        tri_animation_mixer_add_event_listener(amixer, "loop", crosscheck_count_event, &loops);
        tri_animation_mixer_add_event_listener(amixer, "finished", crosscheck_count_event, &loops);
        float animOut[30 * 13];
        int k = 0;
        for (int step = 0; step < 30; step++) {
            if (step == 6) {
                tri_animation_action_set_effective_weight(ra, 1);
                ra->time = 0;
                tri_animation_action_cross_fade_to(wa, ra, 0.6, true);
            }
            tri_animation_mixer_update(amixer, step < 6 ? 0.1 : 0.07);
            animOut[k++] = anode->position.x; animOut[k++] = anode->position.y; animOut[k++] = anode->position.z;
            animOut[k++] = anode->quaternion.x; animOut[k++] = anode->quaternion.y; animOut[k++] = anode->quaternion.z; animOut[k++] = anode->quaternion.w;
            animOut[k++] = bnode->scale.y; animOut[k++] = bnode->position.y;
            animOut[k++] = (float)tri_animation_action_get_effective_weight(wa);
            animOut[k++] = (float)tri_animation_action_get_effective_time_scale(ra);
            animOut[k++] = (float)wa->time + (float)ra->time;
            animOut[k++] = (float)loops;
        }
        out_floats("animation_mixer", animOut, k);
        {
            const float ot5[6] = { 0, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f };
            const float ov5[12] = { 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3 };
            TriKeyframeTrack* opt = tri_vector_keyframe_track_new("a.position", ot5, 6, ov5, 12, 0);
            tri_keyframe_track_optimize(opt);
            float optOut[20]; int ok2 = 0;
            optOut[ok2++] = (float)opt->timeCount;
            for (int i = 0; i < opt->timeCount; i++) optOut[ok2++] = opt->times[i];
            for (int i = 0; i < opt->valueCount; i++) optOut[ok2++] = opt->values[i];
            out_floats("keyframe_track_optimize", optOut, ok2);
            tri_keyframe_track_free(opt);
        }
        /* Skeleton.update: bone matrices after the mixer moved the bones */
        tri_object3d_update_matrix_world(aroot, true);
        TriBone* sbones[1] = { bnode };
        TriMatrix4 inv = tri_mat4_identity(); inv.elements[12] = -1; inv.elements[13] = 0.5f;
        TriSkeleton* skel = tri_skeleton_new(sbones, 1, &inv);
        tri_skeleton_update(skel);
        out_floats("skeleton_bone_matrices", skel->boneMatrices, 16);
        tri_skeleton_dispose(skel);
        tri_animation_mixer_free(amixer);
        tri_animation_clip_free(walk); tri_animation_clip_free(run); tri_animation_clip_free(once);
        tri_object3d_free(aroot);
    }

    /* Texture.updateMatrix (setUvTransform) */
    {
        TriTexture* t = tri_data_texture_new(NULL, 1, 1, TRI_RGBA_FORMAT, TRI_UNSIGNED_BYTE_TYPE);
        t->offset = tri_vec2(0.1f, 0.25f); t->repeat = tri_vec2(2, 3); t->rotation = 0.3f; t->center = tri_vec2(0.5f, 0.5f);
        tri_texture_update_matrix(t);
        out_floats("texture_uv_matrix", t->matrix.elements, 9);
        TriTexture* c = tri_texture_clone(t);
        c->rotation = -1.2f; c->center = tri_vec2(0.2f, 0.9f); c->repeat = tri_vec2(-1, 0.5f);
        tri_texture_update_matrix(c);
        out_floats("texture_uv_matrix_clone", c->matrix.elements, 9);
        tri_texture_dispose(c);
        tri_texture_dispose(t);
    }

    printf("\n}\n");

    tri_object3d_free(ho);
    tri_object3d_free(hp);
    tri_object3d_free(hdl);
    tri_object3d_free(hpc);

    /* release everything, so sanitizer builds can check the free functions for leaks */
    tri_object3d_free(scene); /* frees parent, child and looker too */
    tri_object3d_free(pc);
    tri_object3d_free(oc);
    tri_object3d_free(qobj);
    tri_object3d_free(cam);
    tri_object3d_free(rot);
    tri_object3d_free(dl);
    tri_buffer_geometry_dispose(box);
    tri_buffer_geometry_dispose(sphere);
    tri_buffer_geometry_dispose(partial);
    tri_buffer_geometry_dispose(plane);
    tri_buffer_geometry_dispose(custom);
    tri_object3d_free(inst);
    tri_object3d_free(applied);
    tri_object3d_free(spot);
    tri_buffer_geometry_dispose(knot);
    tri_buffer_geometry_dispose(torus);
    tri_buffer_geometry_dispose(moved);
    if (suzanne) tri_buffer_geometry_dispose(suzanne);
    return 0;
}
