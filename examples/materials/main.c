/*
    materials -- every built-in material on a few shapes, lit by an ambient,
    a directional and two orbiting point lights. Exercises most of trident's
    step-1 API: groups, lights, Phong/Lambert/Normal/Basic, sphere/plane/box.
*/
#include "trident.h"

#include <math.h>

static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriGroup* shapes;
static TriPointLight* light1;
static TriPointLight* light2;
static TriMesh* bulb1;
static TriMesh* bulb2;

static void animate(double time, void* user) {
    (void)user;
    float t = (float)(time * 0.001);

    /* spin every shape a little differently */
    for (int i = 0; i < shapes->childrenCount; i++) {
        TriObject3D* o = shapes->children[i];
        o->rotation.x = t * 0.5f + (float)i;
        o->rotation.y = t * 0.8f + (float)i * 0.5f;
    }
    shapes->rotation.y = sinf(t * 0.3f) * 0.3f;

    light1->position = tri_vec3(cosf(t) * 4.0f, 1.5f, sinf(t) * 4.0f);
    light2->position = tri_vec3(cosf(-t * 0.7f + 2.0f) * 4.0f, -1.0f, sinf(-t * 0.7f + 2.0f) * 4.0f);
    bulb1->position = light1->position;
    bulb2->position = light2->position;

    tri_renderer_render(renderer, scene, camera);
}

static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
}

static TriMesh* add_shape(TriBufferGeometry* geometry, void* material, float x, float y) {
    TriMesh* mesh = tri_mesh_new(geometry, material);
    mesh->position = tri_vec3(x, y, 0);
    tri_object3d_add(shapes, mesh);
    return mesh;
}

int main(void) {
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: materials");

    scene = tri_scene_new();
    scene->background = tri_color_hex(0x15171c);
    scene->hasBackground = true;

    camera = tri_perspective_camera_new(50, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.1f, 100);
    camera->position = tri_vec3(0, 2.5f, 9);
    tri_object3d_look_at(camera, 0, 0, 0);

    /* lights */
    tri_object3d_add(scene, tri_ambient_light_new(0x404050, 1.0f));
    TriDirectionalLight* sun = tri_directional_light_new(0xffffff, 1.5f);
    sun->position = tri_vec3(3, 5, 4);
    tri_object3d_add(scene, sun);
    light1 = tri_point_light_new(0xff8844, 30, 0, 2);
    light2 = tri_point_light_new(0x4488ff, 30, 0, 2);
    tri_object3d_add(scene, light1);
    tri_object3d_add(scene, light2);

    /* little unlit spheres that show where the point lights are */
    TriBufferGeometry* bulbGeometry = tri_sphere_geometry_new(0.08f, 12, 8, 0, 2 * TRI_PI, 0, TRI_PI);
    TriMeshBasicMaterial* bulbMat1 = tri_mesh_basic_material_new();
    bulbMat1->color = tri_color_hex(0xff8844);
    TriMeshBasicMaterial* bulbMat2 = tri_mesh_basic_material_new();
    bulbMat2->color = tri_color_hex(0x4488ff);
    bulb1 = tri_mesh_new(bulbGeometry, bulbMat1);
    bulb2 = tri_mesh_new(bulbGeometry, bulbMat2);
    tri_object3d_add(scene, bulb1);
    tri_object3d_add(scene, bulb2);

    /* materials */
    TriMeshPhongMaterial* phong = tri_mesh_phong_material_new();
    phong->color = tri_color_hex(0xd94f4f);
    phong->specular = tri_color_hex(0x666666);
    phong->shininess = 60;
    TriMeshLambertMaterial* lambert = tri_mesh_lambert_material_new();
    lambert->color = tri_color_hex(0x4fd98a);
    TriMeshNormalMaterial* normal = tri_mesh_normal_material_new();
    TriMeshBasicMaterial* basic = tri_mesh_basic_material_new();
    basic->color = tri_color_hex(0xf2c14e);
    TriMeshPhongMaterial* glass = tri_mesh_phong_material_new();
    glass->color = tri_color_hex(0x88ccff);
    glass->transparent = true;
    glass->opacity = 0.45f;
    glass->shininess = 100;
    glass->specular = tri_color_hex(0xffffff);

    /* shapes */
    shapes = tri_group_new();
    tri_object3d_add(scene, shapes);
    TriBufferGeometry* box = tri_box_geometry_new(1.4f, 1.4f, 1.4f, 1, 1, 1);
    TriBufferGeometry* sphere = tri_sphere_geometry_new(0.9f, 48, 24, 0, 2 * TRI_PI, 0, TRI_PI);
    add_shape(box, phong, -3.0f, 0.9f);
    add_shape(sphere, lambert, -1.0f, 0.9f);
    add_shape(box, normal, 1.0f, 0.9f);
    add_shape(sphere, phong, 3.0f, 0.9f);
    add_shape(sphere, normal, -2.0f, -1.2f);
    add_shape(box, basic, 0.0f, -1.2f);
    add_shape(box, glass, 2.0f, -1.2f);

    /* floor */
    TriMeshPhongMaterial* floorMat = tri_mesh_phong_material_new();
    floorMat->color = tri_color_hex(0x3a3f4b);
    TriMesh* floor = tri_mesh_new(tri_plane_geometry_new(20, 20, 1, 1), floorMat);
    floor->rotation.x = -TRI_PI / 2;
    floor->position.y = -2.4f;
    tri_object3d_add(scene, floor);

    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
