/*
    postprocessing_hdr -- three.js's built-in HDR output path (r187):

        const renderer = new THREE.WebGLRenderer( { outputBufferType: THREE.HalfFloatType } );
        renderer.setEffects( [ bloomPass ] );

    The scene renders into a half-float buffer, the effects run on linear HDR values, and the
    renderer applies tone mapping and the sRGB transfer at the end (no OutputPass needed).
    Bright emissive spheres over a sunlit floor show values far above 1.0 surviving until the
    final AgX curve. tests/web/three_postprocessing_hdr.html is the same scene in three.js.
*/
#include "trident.h"

static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriMesh* knot;
static TriUnrealBloomPass* bloomPass;

static void animate(double time, void* user) {
    (void)user;
    knot->rotation.y = (float)(time / 3000.0);
    knot->rotation.x = (float)(time / 5000.0);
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
    scene->background = tri_color_hex(0x05070a);
    scene->hasBackground = true;
    camera = tri_perspective_camera_new(50, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.1f, 100);
    camera->position = tri_vec3(0, 2.5f, 8);
    tri_object3d_look_at(camera, 0, 0.5f, 0);

    /* const renderer = new THREE.WebGLRenderer( { outputBufferType: THREE.HalfFloatType } );
       renderer.toneMapping = THREE.AgXToneMapping; renderer.toneMappingExposure = 1.2; */
    TriRendererParameters params = { 0 };
    params.outputBufferType = TRI_HALF_FLOAT_TYPE;
    renderer = tri_renderer_new(&params);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: postprocessing_hdr");
    renderer->toneMapping = TRI_AGX_TONE_MAPPING;
    renderer->toneMappingExposure = 1.2f;

    /* scene.add( new THREE.HemisphereLight( 0x8090a0, 0x202020, 0.6 ) );
       const sun = new THREE.DirectionalLight( 0xfff0dd, 6 ); sun.position.set( -3, 6, 2 ); scene.add( sun ); */
    tri_object3d_add(scene, tri_hemisphere_light_new(0x8090a0, 0x202020, 0.6f));
    TriDirectionalLight* sun = tri_directional_light_new(0xfff0dd, 6);
    sun->position = tri_vec3(-3, 6, 2);
    tri_object3d_add(scene, sun);

    TriMeshStandardMaterial* floorMat = tri_mesh_standard_material_new();
    floorMat->color = tri_color_hex(0x808890);
    floorMat->roughness = 0.6f;
    TriMesh* floor = tri_mesh_new(tri_plane_geometry_new(20, 20, 1, 1), floorMat);
    floor->rotation.x = -TRI_PI / 2;
    floor->position.y = -1;
    tri_object3d_add(scene, floor);

    TriMeshStandardMaterial* knotMat = tri_mesh_standard_material_new();
    knotMat->color = tri_color_hex(0xc0a080);
    knotMat->roughness = 0.3f;
    knotMat->metalness = 0.6f;
    knot = tri_mesh_new(tri_torus_knot_geometry_new(0.8f, 0.25f, 128, 16, 2, 3), knotMat);
    knot->position.y = 0.6f;
    tri_object3d_add(scene, knot);

    /* three glowing spheres, emissive far above 1 */
    const uint32_t colors[3] = { 0xff4020, 0x30ff60, 0x4060ff };
    const float intensities[3] = { 4, 8, 16 };
    TriBufferGeometry* ball = tri_sphere_geometry_new(0.35f, 32, 16, 0, TRI_PI * 2, 0, TRI_PI);
    for (int i = 0; i < 3; i++) {
        TriMeshStandardMaterial* m = tri_mesh_standard_material_new();
        m->color = tri_color_hex(0x000000);
        m->emissive = tri_color_hex(colors[i]);
        m->emissiveIntensity = intensities[i];
        TriMesh* s = tri_mesh_new(ball, m);
        s->position = tri_vec3(-2.5f + i * 2.5f, -0.4f, 1.8f);
        tri_object3d_add(scene, s);
    }

    /* const bloomPass = new UnrealBloomPass( new THREE.Vector2( window.innerWidth, window.innerHeight ), 0.6, 0.3, 1.0 );
       renderer.setEffects( [ bloomPass ] ); */
    bloomPass = tri_unreal_bloom_pass_new(tri_vec2((float)tri_window_inner_width(), (float)tri_window_inner_height()), 0.6f, 0.3f, 1.0f);
    void* effects[1] = { bloomPass };
    tri_renderer_set_effects(renderer, effects, 1);

    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
