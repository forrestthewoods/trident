/*
    loader_gltf -- three.js example "webgl_loader_gltf", ported to trident.
    https://threejs.org/examples/#webgl_loader_gltf

    The Khronos DamagedHelmet, lit by an UltraHDR environment (image-based lighting through
    PMREM) that is also the background. Drag to orbit, scroll to zoom.

    The original fetches the Khronos sample-model index and offers every model in a lil-gui
    menu, plus a background blurriness slider. Here the helmet ships with the example
    (assets/models/gltf/DamagedHelmet) and the keyboard drives the slider:
        [ / ]   backgroundBlurriness -/+ 0.1

    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include <math.h>
#include <stdio.h>

static TriPerspectiveCamera* camera;
static TriScene* scene;
static TriRenderer* renderer;
static TriOrbitControls* controls;
static TriGLTF* currentModel;
static TriTimer timer;

/* function fitCameraToSelection( camera, controls, selection, fitOffset = 1.3 ) { ... } */
static void fit_camera_to_selection(TriPerspectiveCamera* cam, TriOrbitControls* ctl, void* selection, float fitOffset) {
    /* const box = new THREE.Box3();
       box.setFromObject( selection ); */
    TriBox3 box = tri_box3_set_from_object(selection);

    /* const size = box.getSize( new THREE.Vector3() );
       const center = box.getCenter( new THREE.Vector3() ); */
    TriVector3 size = tri_box3_get_size(box);
    TriVector3 center = tri_box3_get_center(box);

    /* const maxSize = Math.max( size.x, size.y, size.z );
       const fitHeightDistance = maxSize / ( 2 * Math.tan( Math.PI * camera.fov / 360 ) );
       const distance = fitOffset * fitHeightDistance; */
    float maxSize = fmaxf(size.x, fmaxf(size.y, size.z));
    float fitHeightDistance = maxSize / (2 * tanf(3.14159265358979f * cam->fov / 360));
    float distance = fitOffset * fitHeightDistance;

    /* const direction = controls.target.clone().sub( camera.position ).normalize().multiplyScalar( distance ); */
    TriVector3 direction = tri_vec3_multiply_scalar(tri_vec3_normalize(tri_vec3_sub(ctl->target, cam->position)), distance);

    /* controls.maxDistance = distance * 10;
       controls.minDistance = distance / 10;
       controls.target.copy( center ); */
    ctl->maxDistance = distance * 10;
    ctl->minDistance = distance / 10;
    ctl->target = center;

    /* camera.near = distance / 100;
       camera.far = distance * 100;
       camera.updateProjectionMatrix(); */
    cam->near = distance / 100;
    cam->far = distance * 100;
    tri_camera_update_projection_matrix(cam);

    /* camera.position.copy( controls.target ).sub( direction );
       controls.update(); */
    cam->position = tri_vec3_sub(ctl->target, direction);
    tri_orbit_controls_update(ctl, 0);
}

/* function loadModel( modelInfo ) { ... loader.load( url, async function ( gltf ) { ... } ) } */
static void load_model(const char* url) {
    if (currentModel) {
        tri_gltf_dispose(currentModel); /* also removes it from the scene */
        currentModel = NULL;
    }
    TriGLTF* gltf = tri_gltf_loader_load(url);
    if (!gltf) return;
    currentModel = gltf;
    tri_object3d_add(scene, gltf->scene);
    fit_camera_to_selection(camera, controls, gltf->scene, 1.3f);
}

/* gui.add( scene, 'backgroundBlurriness', 0, 1 ); */
static void on_key(const TriEvent* e, void* user) {
    (void)user;
    if (e->type != TRI_EVENT_KEY_DOWN) return;
    float b = scene->backgroundBlurriness;
    if (e->keyCode == '[') b -= 0.1f;
    else if (e->keyCode == ']') b += 0.1f;
    else return;
    scene->backgroundBlurriness = fminf(1, fmaxf(0, b));
    printf("backgroundBlurriness %.1f\n", scene->backgroundBlurriness);
}

/* function onWindowResize() { ... } */
static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

/* function render() {
       timer.update();
       controls.update();
       if ( mixer ) mixer.update( timer.getDelta() );
       renderer.render( scene, camera );
   } */
static void render(double time, void* user) {
    (void)user;
    tri_timer_update(&timer, time);
    tri_orbit_controls_update(controls, 0);
    tri_renderer_render(renderer, scene, camera);
}

int main(void) {
    /* camera = new THREE.PerspectiveCamera( 45, window.innerWidth / window.innerHeight, 0.25, 20 );
       camera.position.set( - 1.8, 0.6, 2.7 ); */
    camera = tri_perspective_camera_new(45, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.25f, 20);
    camera->position = tri_vec3(-1.8f, 0.6f, 2.7f);

    /* scene = new THREE.Scene(); */
    scene = tri_scene_new();

    /* new UltraHDRLoader().setPath( 'textures/equirectangular/' ).load( 'royal_esplanade_2k.hdr.jpg', function ( texture ) {
           texture.mapping = THREE.EquirectangularReflectionMapping;
           scene.background = texture;
           scene.environment = texture;
           ...  */
    TriTexture* texture = tri_ultrahdr_loader_load("textures/equirectangular/royal_esplanade_2k.hdr.jpg");
    if (texture) {
        texture->mapping = TRI_EQUIRECTANGULAR_REFLECTION_MAPPING;
        scene->backgroundTexture = texture;
        scene->environment = texture;
    }

    /* renderer = new THREE.WebGLRenderer( { antialias: true } );
       renderer.setPixelRatio( window.devicePixelRatio );
       renderer.setSize( window.innerWidth, window.innerHeight );
       renderer.setAnimationLoop( render );   // (last, in main)
       renderer.toneMapping = THREE.ACESFilmicToneMapping; */
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: glTF loader ([ ] background blurriness)");
    renderer->toneMapping = TRI_ACES_FILMIC_TONE_MAPPING;

    /* controls = new OrbitControls( camera, renderer.domElement );
       controls.enableDamping = true;
       controls.minDistance = 2;
       controls.maxDistance = 10;
       controls.target.set( 0, 0, - 0.2 );
       controls.update(); */
    controls = tri_orbit_controls_new(camera);
    controls->enableDamping = true;
    controls->minDistance = 2;
    controls->maxDistance = 10;
    controls->target = tri_vec3(0, 0, -0.2f);
    tri_orbit_controls_update(controls, 0);

    /* model: the original picks DamagedHelmet from the Khronos model index */
    load_model("models/gltf/DamagedHelmet/glTF-Binary/DamagedHelmet.glb");

    timer = tri_timer();
    tri_window_add_event_listener(on_key, NULL);
    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_renderer_set_animation_loop(renderer, render, NULL);
    return 0;
}
