/*
    postprocessing_auto_exposure -- trident's AutoExposurePass in the renderer's HDR effect chain.

        const renderer = new THREE.WebGLRenderer( { outputBufferType: THREE.HalfFloatType } );
        renderer.setEffects( [ autoExposurePass ] );

    The camera swings between a dim corridor and a sunlit opening 40x brighter. The metered
    exposure adapts like an eye: quickly toward bright, slowly toward dark. Press R to reset.
    tests/web/three_postprocessing_auto_exposure.html runs the same pass written for three.js.
*/
#include "trident.h"
#include <math.h>

static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriAutoExposurePass* autoExposure;

static void animate(double time, void* user) {
    (void)user;
    float t = (float)(time / 1000.0);
    tri_object3d_look_at(camera, 6 * sinf(t * 0.9f), 1.2f, -6 * cosf(t * 0.9f));
    tri_renderer_render(renderer, scene, camera);
}

static void on_key(const TriEvent* e, void* user) {
    (void)user;
    if (e->type == TRI_EVENT_KEY_DOWN && e->keyCode == 'R') autoExposure->reset = true;
}

static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

static TriMesh* box(float w, float h, float d, uint32_t color, float x, float y, float z) {
    TriMeshStandardMaterial* m = tri_mesh_standard_material_new();
    m->color = tri_color_hex(color);
    m->roughness = 0.9f;
    TriMesh* b = tri_mesh_new(tri_box_geometry_new(w, h, d, 1, 1, 1), m);
    b->position = tri_vec3(x, y, z);
    tri_object3d_add(scene, b);
    return b;
}

int main(void) {
    scene = tri_scene_new();
    scene->background = tri_color_hex(0x000000);
    scene->hasBackground = true;
    camera = tri_perspective_camera_new(60, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.1f, 100);
    camera->position = tri_vec3(0, 1.2f, 0);

    TriRendererParameters params = { 0 };
    params.outputBufferType = TRI_HALF_FLOAT_TYPE;
    renderer = tri_renderer_new(&params);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: postprocessing_auto_exposure");
    renderer->toneMapping = TRI_AGX_TONE_MAPPING;

    /* dim corridor behind the camera, bright opening in front */
    tri_object3d_add(scene, tri_ambient_light_new(0x404858, 0.15f));
    box(12, 0.2f, 12, 0x707070, 0, -0.1f, 0);       /* floor */
    box(0.2f, 4, 12, 0x605850, -6, 2, 0);           /* walls */
    box(0.2f, 4, 12, 0x605850, 6, 2, 0);
    box(12, 4, 0.2f, 0x504840, 0, 2, 6);
    for (int i = 0; i < 4; i++) box(0.8f, 0.8f + i * 0.4f, 0.8f, 0x9a8a70, -3 + i * 2, 0.4f + i * 0.2f, 3.5f);

    TriMeshBasicMaterial* skyMat = tri_mesh_basic_material_new();
    skyMat->color = tri_color_rgb(8, 7.2f, 6);           /* HDR: far above 1 */
    TriMesh* opening = tri_mesh_new(tri_plane_geometry_new(8, 3.5f, 1, 1), skyMat);
    opening->position = tri_vec3(0, 1.9f, -6);
    tri_object3d_add(scene, opening);
    TriPointLight* bounce = tri_point_light_new(0xffe8c8, 40, 0, 2);
    bounce->position = tri_vec3(0, 1.5f, -4.5f);
    tri_object3d_add(scene, bounce);

    autoExposure = tri_auto_exposure_pass_new();
    void* effects[1] = { autoExposure };
    tri_renderer_set_effects(renderer, effects, 1);

    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_window_add_event_listener(on_key, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
