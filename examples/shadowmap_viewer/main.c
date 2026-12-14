/*
    shadowmap_viewer -- three.js example "webgl_shadowmap_viewer", ported to trident.
    https://threejs.org/examples/#webgl_shadowmap_viewer

    A spot light and a directional light cast shadows from a spinning torus knot and cube.
    CameraHelpers show the two shadow cameras, and ShadowMapViewers draw both shadow maps
    in the top-left corner. Drag to orbit, scroll to zoom.

    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include <math.h>

#define PI 3.14159265358979323846f

static TriPerspectiveCamera* camera;
static TriScene* scene;
static TriRenderer* renderer;
static TriTimer timer;
static TriStats* stats;
static TriDirectionalLight* dirLight;
static TriSpotLight* spotLight;
static TriMesh *torusKnot, *cube;
static TriShadowMapViewer *dirLightShadowMapViewer, *spotLightShadowMapViewer;
static TriOrbitControls* controls;

static void init_scene(void) {
    /* camera = new THREE.PerspectiveCamera( 45, window.innerWidth / window.innerHeight, 1, 1000 );
       camera.position.set( 0, 15, 35 ); */
    camera = tri_perspective_camera_new(45, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 1, 1000);
    camera->position = tri_vec3(0, 15, 35);

    /* scene = new THREE.Scene(); */
    scene = tri_scene_new();

    /* scene.add( new THREE.AmbientLight( 0x404040, 3 ) ); */
    tri_object3d_add(scene, tri_ambient_light_new(0x404040, 3));

    /* spotLight = new THREE.SpotLight( 0xffffff, 500 );
       spotLight.name = 'Spot Light';
       spotLight.angle = Math.PI / 5;
       spotLight.penumbra = 0.3;
       spotLight.position.set( 10, 10, 5 );
       spotLight.castShadow = true;
       spotLight.shadow.camera.near = 8;
       spotLight.shadow.camera.far = 30;
       spotLight.shadow.mapSize.width = 1024;
       spotLight.shadow.mapSize.height = 1024;
       scene.add( spotLight ); */
    spotLight = tri_spot_light_new(0xffffff, 500, 0, PI / 3, 0, 2);
    tri_object3d_set_name(spotLight, "Spot Light");
    spotLight->angle = PI / 5;
    spotLight->penumbra = 0.3f;
    spotLight->position = tri_vec3(10, 10, 5);
    spotLight->castShadow = true;
    TriPerspectiveCamera* spotCamera = (TriPerspectiveCamera*)spotLight->shadow->camera;
    spotCamera->near = 8;
    spotCamera->far = 30;
    spotLight->shadow->mapSize = tri_vec2(1024, 1024);
    tri_object3d_add(scene, spotLight);

    /* scene.add( new THREE.CameraHelper( spotLight.shadow.camera ) ); */
    tri_object3d_add(scene, tri_camera_helper_new(spotLight->shadow->camera));

    /* dirLight = new THREE.DirectionalLight( 0xffffff, 3 );
       dirLight.name = 'Dir. Light';
       dirLight.position.set( 0, 10, 0 );
       dirLight.castShadow = true;
       dirLight.shadow.camera.near = 1;
       dirLight.shadow.camera.far = 10;
       dirLight.shadow.camera.right = 15;
       dirLight.shadow.camera.left = - 15;
       dirLight.shadow.camera.top	= 15;
       dirLight.shadow.camera.bottom = - 15;
       dirLight.shadow.mapSize.width = 1024;
       dirLight.shadow.mapSize.height = 1024;
       scene.add( dirLight ); */
    dirLight = tri_directional_light_new(0xffffff, 3);
    tri_object3d_set_name(dirLight, "Dir. Light");
    dirLight->position = tri_vec3(0, 10, 0);
    dirLight->castShadow = true;
    TriOrthographicCamera* dirCamera = (TriOrthographicCamera*)dirLight->shadow->camera;
    dirCamera->near = 1;
    dirCamera->far = 10;
    dirCamera->right = 15;
    dirCamera->left = -15;
    dirCamera->top = 15;
    dirCamera->bottom = -15;
    dirLight->shadow->mapSize = tri_vec2(1024, 1024);
    tri_object3d_add(scene, dirLight);

    /* scene.add( new THREE.CameraHelper( dirLight.shadow.camera ) ); */
    tri_object3d_add(scene, tri_camera_helper_new(dirLight->shadow->camera));

    /* let geometry = new THREE.TorusKnotGeometry( 25, 8, 75, 20 );
       let material = new THREE.MeshPhongMaterial( { color: 0xff0000, shininess: 150, specular: 0x222222 } );
       torusKnot = new THREE.Mesh( geometry, material );
       torusKnot.scale.multiplyScalar( 1 / 18 );
       torusKnot.position.y = 3;
       torusKnot.castShadow = true;
       torusKnot.receiveShadow = true;
       scene.add( torusKnot ); */
    TriBufferGeometry* geometry = tri_torus_knot_geometry_new(25, 8, 75, 20, 2, 3);
    TriMeshPhongMaterial* material = tri_mesh_phong_material_new();
    material->color = tri_color_hex(0xff0000);
    material->shininess = 150;
    material->specular = tri_color_hex(0x222222);
    torusKnot = tri_mesh_new(geometry, material);
    torusKnot->scale = tri_vec3_multiply_scalar(torusKnot->scale, 1.0f / 18.0f);
    torusKnot->position.y = 3;
    torusKnot->castShadow = true;
    torusKnot->receiveShadow = true;
    tri_object3d_add(scene, torusKnot);

    /* geometry = new THREE.BoxGeometry( 3, 3, 3 );
       cube = new THREE.Mesh( geometry, material );
       cube.position.set( 8, 3, 8 );
       cube.castShadow = true;
       cube.receiveShadow = true;
       scene.add( cube ); */
    geometry = tri_box_geometry_new(3, 3, 3, 1, 1, 1);
    cube = tri_mesh_new(geometry, material);
    cube->position = tri_vec3(8, 3, 8);
    cube->castShadow = true;
    cube->receiveShadow = true;
    tri_object3d_add(scene, cube);

    /* geometry = new THREE.BoxGeometry( 10, 0.15, 10 );
       material = new THREE.MeshPhongMaterial( { color: 0xa0adaf, shininess: 150, specular: 0x111111 } );
       const ground = new THREE.Mesh( geometry, material );
       ground.scale.multiplyScalar( 3 );
       ground.castShadow = false;
       ground.receiveShadow = true;
       scene.add( ground ); */
    geometry = tri_box_geometry_new(10, 0.15f, 10, 1, 1, 1);
    material = tri_mesh_phong_material_new();
    material->color = tri_color_hex(0xa0adaf);
    material->shininess = 150;
    material->specular = tri_color_hex(0x111111);
    TriMesh* ground = tri_mesh_new(geometry, material);
    ground->scale = tri_vec3_multiply_scalar(ground->scale, 3);
    ground->castShadow = false;
    ground->receiveShadow = true;
    tri_object3d_add(scene, ground);
}

/* function resizeShadowMapViewers() { ... } */
static void resize_shadow_map_viewers(void) {
    float size = (float)tri_window_inner_width() * 0.15f;

    /* dirLightShadowMapViewer.position.x = 10; ... .update(); */
    dirLightShadowMapViewer->position.x = 10;
    dirLightShadowMapViewer->position.y = 10;
    dirLightShadowMapViewer->size.width = size;
    dirLightShadowMapViewer->size.height = size;
    tri_shadow_map_viewer_update(dirLightShadowMapViewer); /* required when setting position or size directly */

    /* spotLightShadowMapViewer.size.set( size, size );
       spotLightShadowMapViewer.position.set( size + 20, 10 ); */
    tri_shadow_map_viewer_set_size(spotLightShadowMapViewer, size, size);
    tri_shadow_map_viewer_set_position(spotLightShadowMapViewer, size + 20, 10);
}

/* function initShadowMapViewers() { ... } */
static void init_shadow_map_viewers(void) {
    dirLightShadowMapViewer = tri_shadow_map_viewer_new(dirLight);
    spotLightShadowMapViewer = tri_shadow_map_viewer_new(spotLight);
    resize_shadow_map_viewers();
}

/* function initMisc() { ... } */
static void init_misc(void) {
    /* renderer = new THREE.WebGLRenderer( { antialias: true } );
       renderer.setPixelRatio( window.devicePixelRatio );
       renderer.setSize( window.innerWidth, window.innerHeight );
       renderer.shadowMap.enabled = true;
       renderer.shadowMap.type = THREE.BasicShadowMap; */
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: shadow map viewer");
    renderer->shadowMap.enabled = true;
    renderer->shadowMap.type = TRI_BASIC_SHADOW_MAP;

    /* const controls = new OrbitControls( camera, renderer.domElement );
       controls.target.set( 0, 2, 0 );
       controls.update(); */
    controls = tri_orbit_controls_new(camera);
    controls->target = tri_vec3(0, 2, 0);
    tri_orbit_controls_update(controls, 0);

    /* timer = new THREE.Timer(); */
    timer = tri_timer();

    /* stats = new Stats(); */
    stats = tri_stats_new();
}

/* function onWindowResize() { ... } */
static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    resize_shadow_map_viewers();
    tri_shadow_map_viewer_update_for_window_resize(dirLightShadowMapViewer);
    tri_shadow_map_viewer_update_for_window_resize(spotLightShadowMapViewer);
}

/* function render() { ... } */
static void render(void) {
    float delta = tri_timer_get_delta(&timer);

    /* renderScene(); */
    tri_renderer_render(renderer, scene, camera);

    /* renderShadowMapViewers(); */
    tri_shadow_map_viewer_render(dirLightShadowMapViewer, renderer);
    tri_shadow_map_viewer_render(spotLightShadowMapViewer, renderer);

    torusKnot->rotation.x += 0.25f * delta;
    torusKnot->rotation.y += 2 * delta;
    torusKnot->rotation.z += 1 * delta;

    cube->rotation.x += 0.25f * delta;
    cube->rotation.y += 2 * delta;
    cube->rotation.z += 1 * delta;
}

/* function animate() { timer.update(); render(); stats.update(); } */
static void animate(double time, void* user) {
    (void)user;
    tri_timer_update(&timer, time);
    render();
    tri_stats_update(stats);
}

int main(void) {
    init_scene();
    init_shadow_map_viewers();
    init_misc();
    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
