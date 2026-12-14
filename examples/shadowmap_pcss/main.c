/*
    shadowmap_pcss -- percentage-closer soft shadows (renderer.shadowMap.type = TRI_PCSS_SHADOW_MAP).

    three.js has no built-in PCSS (its old webgl_shadowmap_pcss example patched the shadow
    shader chunk), so this is a trident addition. Shadows stay sharp where a caster touches the
    ground and widen with the gap: the pillars' shadows harden at their feet, the floating
    spheres' shadows soften with height. shadow.lightSize is the sun's angular diameter.
    tests/web/three_shadowmap_pcss.html patches three.js's BasicShadowMap chunk with the same
    algorithm for the pixel comparison.
*/
#include "trident.h"
#include <math.h>

static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriMesh* spheres[5];

static void animate(double time, void* user) {
    (void)user;
    float t = (float)(time / 1000.0);
    for (int i = 0; i < 5; i++) spheres[i]->position.y = 0.6f + i * 0.45f + 0.3f * sinf(t * 1.3f + i);
    tri_renderer_render(renderer, scene, camera);
}

static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

int main(void) {
    scene = tri_scene_new();
    scene->background = tri_color_hex(0xcfd8e0);
    scene->hasBackground = true;
    camera = tri_perspective_camera_new(45, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.1f, 100);
    camera->position = tri_vec3(6, 6, 10);
    tri_object3d_look_at(camera, 0, 0.8f, 0);

    renderer = tri_renderer_new(NULL);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: shadowmap_pcss");
    renderer->shadowMap.enabled = true;
    renderer->shadowMap.type = TRI_PCSS_SHADOW_MAP;

    tri_object3d_add(scene, tri_hemisphere_light_new(0xdde8ff, 0x606060, 1.0f));
    TriDirectionalLight* sun = tri_directional_light_new(0xfff4e0, 3);
    sun->position = tri_vec3(-5, 10, -6);
    sun->castShadow = true;
    TriOrthographicCamera* sc = (TriOrthographicCamera*)sun->shadow->camera;
    sc->left = -8; sc->right = 8; sc->top = 8; sc->bottom = -8; sc->near = 1; sc->far = 30;
    sun->shadow->mapSize = tri_vec2(1024, 1024);
    sun->shadow->bias = -0.0005f;
    sun->shadow->lightSize = 0.06f;
    sun->shadow->maxRadius = 20;
    tri_object3d_add(scene, sun);

    TriMeshStandardMaterial* floorMat = tri_mesh_standard_material_new();
    floorMat->color = tri_color_hex(0xe8e4dc);
    TriMesh* floor = tri_mesh_new(tri_plane_geometry_new(20, 20, 1, 1), floorMat);
    floor->rotation.x = -TRI_PI / 2;
    floor->receiveShadow = true;
    tri_object3d_add(scene, floor);

    TriMeshStandardMaterial* pillarMat = tri_mesh_standard_material_new();
    pillarMat->color = tri_color_hex(0x8899aa);
    pillarMat->roughness = 0.5f;
    for (int i = 0; i < 3; i++) {
        TriMesh* p = tri_mesh_new(tri_box_geometry_new(0.4f, 3.0f, 0.4f, 1, 1, 1), pillarMat);
        p->position = tri_vec3(-3 + i * 1.2f, 1.5f, -2.5f);
        p->castShadow = true;
        p->receiveShadow = true;
        tri_object3d_add(scene, p);
    }

    TriMeshStandardMaterial* ballMat = tri_mesh_standard_material_new();
    ballMat->color = tri_color_hex(0xd07a4a);
    ballMat->roughness = 0.35f;
    TriBufferGeometry* ball = tri_sphere_geometry_new(0.45f, 32, 16, 0, TRI_PI * 2, 0, TRI_PI);
    for (int i = 0; i < 5; i++) {
        spheres[i] = tri_mesh_new(ball, ballMat);
        spheres[i]->position = tri_vec3(-2 + i * 1.3f, 1, 1.2f);
        spheres[i]->castShadow = true;
        tri_object3d_add(scene, spheres[i]);
    }

    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
