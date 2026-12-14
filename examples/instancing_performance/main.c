/*
    instancing_performance -- three.js example "webgl_instancing_performance", ported to trident.
    https://threejs.org/examples/#webgl_instancing_performance

    1000 Suzanne heads drawn three ways: one InstancedMesh (1 draw call), one merged
    geometry (1 draw call, lots of memory) or 1000 separate meshes (1000 draw calls).
    The original uses lil-gui; here the keyboard does the same job:
        1 / 2 / 3   method: INSTANCED / MERGED / NAIVE
        + / -       double / halve the count (1 to 10000)
    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include <stdio.h>
#include <stdlib.h>

/* const Method = { INSTANCED: 'INSTANCED', MERGED: 'MERGED', NAIVE: 'NAIVE' }; */
typedef enum { METHOD_INSTANCED, METHOD_MERGED, METHOD_NAIVE } Method;
static const char* methodNames[] = { "INSTANCED", "MERGED", "NAIVE" };

/* const api = { method: Method.INSTANCED, count: 1000 }; */
static struct { Method method; int count; } api = { METHOD_INSTANCED, 1000 };

static TriPerspectiveCamera* camera;
static TriOrbitControls* controls;
static TriScene* scene;
static TriRenderer* renderer;
static TriMeshNormalMaterial* material;
static TriStats* stats;

/* What clean() has to dispose: the loaded geometry, the merged geometry and the meshes. */
static TriBufferGeometry* sourceGeometry;
static TriBufferGeometry* mergedGeometry;

/* function clean() {
       const meshes = [];
       scene.traverse( function ( object ) { if ( object.isMesh ) meshes.push( object ); } );
       for ( const mesh of meshes ) { mesh.material.dispose(); mesh.geometry.dispose(); scene.remove( mesh ); }
   } */
static void clean(void) {
    while (scene->childrenCount > 0) tri_object3d_free(scene->children[scene->childrenCount - 1]);
    if (material) tri_material_dispose(material);
    if (sourceGeometry) tri_buffer_geometry_dispose(sourceGeometry);
    if (mergedGeometry) tri_buffer_geometry_dispose(mergedGeometry);
    material = NULL;
    sourceGeometry = mergedGeometry = NULL;
}

/* const randomizeMatrix = function () {
       ...
       return function ( matrix ) {
           position.x = Math.random() * 40 - 20;
           position.y = Math.random() * 40 - 20;
           position.z = Math.random() * 40 - 20;
           quaternion.random();
           scale.x = scale.y = scale.z = Math.random() * 1;
           matrix.compose( position, quaternion, scale );
       };
   }(); */
static TriMatrix4 randomize_matrix(void) {
    TriVector3 position;
    position.x = (float)(tri_math_random() * 40 - 20);
    position.y = (float)(tri_math_random() * 40 - 20);
    position.z = (float)(tri_math_random() * 40 - 20);
    TriQuaternion quaternion = tri_quat_random();
    float s = (float)(tri_math_random() * 1);
    return tri_mat4_compose(position, quaternion, tri_vec3(s, s, s));
}

/* function makeInstanced( geometry ) {
       const matrix = new THREE.Matrix4();
       const mesh = new THREE.InstancedMesh( geometry, material, api.count );
       for ( let i = 0; i < api.count; i ++ ) { randomizeMatrix( matrix ); mesh.setMatrixAt( i, matrix ); }
       scene.add( mesh );
   } */
static void make_instanced(TriBufferGeometry* geometry) {
    TriInstancedMesh* mesh = tri_instanced_mesh_new(geometry, material, api.count);
    for (int i = 0; i < api.count; i++) {
        TriMatrix4 matrix = randomize_matrix();
        tri_instanced_mesh_set_matrix_at(mesh, i, &matrix);
    }
    tri_object3d_add(scene, mesh);
    printf("INSTANCED: 1 draw call\n");
}

/* function makeMerged( geometry ) {
       const geometries = [];
       for ( let i = 0; i < api.count; i ++ ) {
           randomizeMatrix( matrix );
           const instanceGeometry = geometry.clone();
           instanceGeometry.applyMatrix4( matrix );
           geometries.push( instanceGeometry );
       }
       const mergedGeometry = BufferGeometryUtils.mergeGeometries( geometries );
       scene.add( new THREE.Mesh( mergedGeometry, material ) );
   } */
static void make_merged(TriBufferGeometry* geometry) {
    TriBufferGeometry** geometries = (TriBufferGeometry**)malloc(sizeof(TriBufferGeometry*) * (size_t)api.count);
    for (int i = 0; i < api.count; i++) {
        TriMatrix4 matrix = randomize_matrix();
        geometries[i] = tri_buffer_geometry_clone(geometry);
        tri_buffer_geometry_apply_matrix4(geometries[i], &matrix);
    }
    mergedGeometry = tri_merge_geometries(geometries, api.count, false);
    for (int i = 0; i < api.count; i++) tri_buffer_geometry_dispose(geometries[i]);
    free(geometries);
    tri_object3d_add(scene, tri_mesh_new(mergedGeometry, material));
    printf("MERGED: 1 draw call\n");
}

/* function makeNaive( geometry ) {
       for ( let i = 0; i < api.count; i ++ ) {
           randomizeMatrix( matrix );
           const mesh = new THREE.Mesh( geometry, material );
           mesh.applyMatrix4( matrix );
           scene.add( mesh );
       }
   } */
static void make_naive(TriBufferGeometry* geometry) {
    for (int i = 0; i < api.count; i++) {
        TriMatrix4 matrix = randomize_matrix();
        TriMesh* mesh = tri_mesh_new(geometry, material);
        tri_object3d_apply_matrix4(mesh, &matrix);
        tri_object3d_add(scene, mesh);
    }
    printf("NAIVE: %d draw calls\n", api.count);
}

/* function initMesh() {
       clean();
       new THREE.BufferGeometryLoader().setPath( 'models/json/' ).load( 'suzanne_buffergeometry.json', function ( geometry ) {
           material = new THREE.MeshNormalMaterial();
           geometry.computeVertexNormals();
           switch ( api.method ) { ... }
       } );
   } */
static void init_mesh(void) {
    clean();
    TriBufferGeometry* geometry = tri_buffer_geometry_loader_load("models/json/suzanne_buffergeometry.json");
    if (!geometry) return;
    sourceGeometry = geometry;
    material = tri_mesh_normal_material_new();
    tri_buffer_geometry_compute_vertex_normals(geometry);
    switch (api.method) {
    case METHOD_INSTANCED: make_instanced(geometry); break;
    case METHOD_MERGED: make_merged(geometry); break;
    case METHOD_NAIVE: make_naive(geometry); break;
    }
}

/* gui.add( api, 'method', Method ).onChange( initMesh );
   gui.add( api, 'count', 1, 10000 ).step( 1 ).onChange( initMesh ); */
static void on_key(const TriEvent* e, void* user) {
    (void)user;
    if (e->type != TRI_EVENT_KEY_DOWN) return;
    int count = api.count;
    Method method = api.method;
    if (e->keyCode == '1') method = METHOD_INSTANCED;
    else if (e->keyCode == '2') method = METHOD_MERGED;
    else if (e->keyCode == '3') method = METHOD_NAIVE;
    else if (e->keyCode == '=' || e->keyCode == 334 /* keypad + */) count = count * 2 > 10000 ? 10000 : count * 2;
    else if (e->keyCode == '-' || e->keyCode == 333 /* keypad - */) count = count / 2 < 1 ? 1 : count / 2;
    else return;
    if (method == api.method && count == api.count) return;
    api.method = method;
    api.count = count;
    printf("method %s, count %d\n", methodNames[api.method], api.count);
    init_mesh();
}

/* function onWindowResize() { ... } */
static void on_window_resize(void* user) {
    (void)user;
    int width = tri_window_inner_width(), height = tri_window_inner_height();
    camera->aspect = (float)width / (float)height;
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, width, height);
}

/* function animate() {
       controls.update();
       renderer.render( scene, camera );
       stats.update();
   } */
static void animate(double time, void* user) {
    (void)time;
    (void)user;
    tri_orbit_controls_update(controls, 0);
    tri_renderer_render(renderer, scene, camera);
    tri_stats_update(stats);
}

/* function init() { ... } */
static void init(void) {
    int width = tri_window_inner_width();
    int height = tri_window_inner_height();

    /* camera = new THREE.PerspectiveCamera( 70, width / height, 1, 100 );
       camera.position.z = 30; */
    camera = tri_perspective_camera_new(70, (float)width / (float)height, 1, 100);
    camera->position.z = 30;

    /* renderer = new THREE.WebGLRenderer( { antialias: true } );
       renderer.setPixelRatio( window.devicePixelRatio );
       renderer.setSize( width, height );
       renderer.setAnimationLoop( animate );   // (last, in main) */
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, width, height);
    tri_renderer_set_title(renderer, "trident: instancing performance (1/2/3 method, +/- count)");

    /* scene = new THREE.Scene();
       scene.background = new THREE.Color( 0xffffff ); */
    scene = tri_scene_new();
    scene->background = tri_color_hex(0xffffff);
    scene->hasBackground = true;

    /* controls = new OrbitControls( camera, renderer.domElement );
       controls.autoRotate = true; */
    controls = tri_orbit_controls_new(camera);
    controls->autoRotate = true;

    /* stats = new Stats(); */
    stats = tri_stats_new();

    tri_window_add_event_listener(on_key, NULL);

    /* window.addEventListener( 'resize', onWindowResize ); */
    tri_window_add_resize_listener(on_window_resize, NULL);
}

int main(void) {
    init();
    init_mesh();
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
