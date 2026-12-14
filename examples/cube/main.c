/*
    cube -- the three.js "Creating a scene" manual example, ported to trident.
    https://threejs.org/manual/#en/creating-a-scene

    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"

static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriMesh* cube;

/* function animate( time ) {
       cube.rotation.x = time / 2000;
       cube.rotation.y = time / 1000;
       renderer.render( scene, camera );
   } */
static void animate(double time, void* user) {
    (void)user;
    cube->rotation.x = (float)(time / 2000.0);
    cube->rotation.y = (float)(time / 1000.0);
    tri_renderer_render(renderer, scene, camera);
}

/* function onWindowResize() {
       camera.aspect = window.innerWidth / window.innerHeight;
       camera.updateProjectionMatrix();
       renderer.setSize( window.innerWidth, window.innerHeight );
   } */
static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

int main(void) {
    /* const scene = new THREE.Scene();
       const camera = new THREE.PerspectiveCamera( 75, window.innerWidth / window.innerHeight, 0.1, 1000 ); */
    scene = tri_scene_new();
    camera = tri_perspective_camera_new(75, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.1f, 1000);

    /* const renderer = new THREE.WebGLRenderer();
       renderer.setSize( window.innerWidth, window.innerHeight );
       renderer.setAnimationLoop( animate );   // (moved to the end, see below)
       document.body.appendChild( renderer.domElement ); */
    renderer = tri_renderer_new(NULL);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: cube");

    /* const geometry = new THREE.BoxGeometry( 1, 1, 1 );
       const material = new THREE.MeshBasicMaterial( { color: 0x00ff00 } );
       const cube = new THREE.Mesh( geometry, material );
       scene.add( cube ); */
    TriBufferGeometry* geometry = tri_box_geometry_new(1, 1, 1, 1, 1, 1);
    TriMeshBasicMaterial* material = tri_mesh_basic_material_new();
    material->color = tri_color_hex(0x00ff00);
    cube = tri_mesh_new(geometry, material);
    tri_object3d_add(scene, cube);

    /* camera.position.z = 5; */
    camera->position.z = 5;

    /* window.addEventListener( 'resize', onWindowResize ); */
    tri_window_add_resize_listener(on_window_resize, NULL);

    /* In C the loop starts here: on desktop this call blocks until the window closes,
       on the web it returns right away and the browser drives the loop. */
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
