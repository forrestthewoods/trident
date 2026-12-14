/*
    shadowmap_vsm -- three.js example "webgl_shadowmap_vsm", ported to trident.
    https://threejs.org/examples/#webgl_shadowmap_vsm

    Variance shadow maps: a spot light and an orbiting directional light cast soft, blurred
    shadows from a tumbling torus knot and four pillars. Drag to orbit, scroll to zoom.
    The lil-gui panel (shadow radius / blur samples) is not ported; press 1 / 2 to cycle the
    blur radius and sample count instead.

    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include <math.h>
#include <stdlib.h>

#define PI 3.14159265358979323846f

static TriPerspectiveCamera* camera;
static TriScene* scene;
static TriRenderer* renderer;
static TriTimer timer;
static TriStats* stats;
static TriDirectionalLight* dirLight;
static TriSpotLight* spotLight;
static TriMesh* torusKnot;
static TriGroup* dirGroup;
static TriOrbitControls* controls;

static void init_scene(void) {
    /* camera = new THREE.PerspectiveCamera( 45, window.innerWidth / window.innerHeight, 1, 1000 );
       camera.position.set( 0, 10, 30 ); */
    camera = tri_perspective_camera_new(45, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 1, 1000);
    camera->position = tri_vec3(0, 10, 30);

    /* scene = new THREE.Scene();
       scene.background = new THREE.Color( 0x222244 );
       scene.fog = new THREE.Fog( 0x222244, 50, 100 ); */
    scene = tri_scene_new();
    scene->background = tri_color_hex(0x222244);
    scene->hasBackground = true;
    scene->fog = tri_fog(0x222244, 50, 100);

    /* scene.add( new THREE.AmbientLight( 0x444444 ) ); */
    tri_object3d_add(scene, tri_ambient_light_new(0x444444, 1));

    /* spotLight = new THREE.SpotLight( 0xff8888, 400 );
       spotLight.angle = Math.PI / 5;
       spotLight.penumbra = 0.3;
       spotLight.position.set( 8, 10, 5 );
       spotLight.castShadow = true;
       spotLight.shadow.camera.near = 8;
       spotLight.shadow.camera.far = 200;
       spotLight.shadow.mapSize.width = 256;
       spotLight.shadow.mapSize.height = 256;
       spotLight.shadow.bias = - 0.002;
       spotLight.shadow.radius = 4;
       scene.add( spotLight ); */
    spotLight = tri_spot_light_new(0xff8888, 400, 0, PI / 3, 0, 2);
    spotLight->angle = PI / 5;
    spotLight->penumbra = 0.3f;
    spotLight->position = tri_vec3(8, 10, 5);
    spotLight->castShadow = getenv("NOSPOT") == NULL;
    TriPerspectiveCamera* spotCamera = (TriPerspectiveCamera*)spotLight->shadow->camera;
    spotCamera->near = 8;
    spotCamera->far = 200;
    spotLight->shadow->mapSize = tri_vec2(256, 256);
    spotLight->shadow->bias = -0.002f;
    spotLight->shadow->radius = 4;
    tri_object3d_add(scene, spotLight);

    /* dirLight = new THREE.DirectionalLight( 0x8888ff, 3 );
       dirLight.position.set( 3, 12, 17 );
       dirLight.castShadow = true;
       dirLight.shadow.camera.near = 0.1;
       dirLight.shadow.camera.far = 500;
       dirLight.shadow.camera.right = 17;
       dirLight.shadow.camera.left = - 17;
       dirLight.shadow.camera.top	= 17;
       dirLight.shadow.camera.bottom = - 17;
       dirLight.shadow.mapSize.width = 512;
       dirLight.shadow.mapSize.height = 512;
       dirLight.shadow.radius = 4;
       dirLight.shadow.bias = - 0.0005; */
    dirLight = tri_directional_light_new(0x8888ff, 3);
    dirLight->position = tri_vec3(3, 12, 17);
    dirLight->castShadow = true;
    TriOrthographicCamera* dirCamera = (TriOrthographicCamera*)dirLight->shadow->camera;
    dirCamera->near = 0.1f;
    dirCamera->far = 500;
    dirCamera->right = 17;
    dirCamera->left = -17;
    dirCamera->top = 17;
    dirCamera->bottom = -17;
    dirLight->shadow->mapSize = tri_vec2(512, 512);
    dirLight->shadow->radius = 4;
    dirLight->shadow->bias = -0.0005f;

    /* dirGroup = new THREE.Group();
       dirGroup.add( dirLight );
       scene.add( dirGroup ); */
    dirGroup = tri_group_new();
    tri_object3d_add(dirGroup, dirLight);
    tri_object3d_add(scene, dirGroup);

    /* const geometry = new THREE.TorusKnotGeometry( 25, 8, 75, 20 );
       const material = new THREE.MeshPhongMaterial( { color: 0x999999, shininess: 0, specular: 0x222222 } );
       torusKnot = new THREE.Mesh( geometry, material );
       torusKnot.scale.multiplyScalar( 1 / 18 );
       torusKnot.position.y = 3;
       torusKnot.castShadow = true;
       torusKnot.receiveShadow = true;
       scene.add( torusKnot ); */
    TriBufferGeometry* geometry = tri_torus_knot_geometry_new(25, 8, 75, 20, 2, 3);
    TriMeshPhongMaterial* material = tri_mesh_phong_material_new();
    material->color = tri_color_hex(0x999999);
    material->shininess = 0;
    material->specular = tri_color_hex(0x222222);
    torusKnot = tri_mesh_new(geometry, material);
    torusKnot->scale = tri_vec3_multiply_scalar(torusKnot->scale, 1.0f / 18.0f);
    torusKnot->position.y = 3;
    torusKnot->castShadow = true;
    torusKnot->receiveShadow = true;
    tri_object3d_add(scene, torusKnot);

    /* const cylinderGeometry = new THREE.CylinderGeometry( 0.75, 0.75, 7, 32 );
       const pillar1 = new THREE.Mesh( cylinderGeometry, material );
       pillar1.position.set( 8, 3.5, 8 );
       pillar1.castShadow = true;
       pillar1.receiveShadow = true;
       const pillar2 = pillar1.clone(); pillar2.position.set( 8, 3.5, - 8 );
       const pillar3 = pillar1.clone(); pillar3.position.set( - 8, 3.5, 8 );
       const pillar4 = pillar1.clone(); pillar4.position.set( - 8, 3.5, - 8 );
       scene.add( pillar1 ); ... scene.add( pillar4 ); */
    TriBufferGeometry* cylinderGeometry = tri_cylinder_geometry_new(0.75f, 0.75f, 7, 32, 1, false, 0, 2 * PI);
    const float pillarXZ[4][2] = { { 8, 8 }, { 8, -8 }, { -8, 8 }, { -8, -8 } };
    for (int i = 0; i < 4; i++) {
        TriMesh* pillar = tri_mesh_new(cylinderGeometry, material);
        pillar->position = tri_vec3(pillarXZ[i][0], 3.5f, pillarXZ[i][1]);
        pillar->castShadow = true;
        pillar->receiveShadow = true;
        tri_object3d_add(scene, pillar);
    }

    /* const planeGeometry = new THREE.PlaneGeometry( 200, 200 );
       const planeMaterial = new THREE.MeshPhongMaterial( { color: 0x999999, shininess: 0, specular: 0x111111 } );
       const ground = new THREE.Mesh( planeGeometry, planeMaterial );
       ground.rotation.x = - Math.PI / 2;
       ground.scale.multiplyScalar( 3 );
       ground.castShadow = true;
       ground.receiveShadow = true;
       scene.add( ground ); */
    TriBufferGeometry* planeGeometry = tri_plane_geometry_new(200, 200, 1, 1);
    TriMeshPhongMaterial* planeMaterial = tri_mesh_phong_material_new();
    planeMaterial->color = tri_color_hex(0x999999);
    planeMaterial->shininess = 0;
    planeMaterial->specular = tri_color_hex(0x111111);
    TriMesh* ground = tri_mesh_new(planeGeometry, planeMaterial);
    ground->rotation.x = -PI / 2;
    ground->scale = tri_vec3_multiply_scalar(ground->scale, 3);
    ground->castShadow = true;
    ground->receiveShadow = true;
    tri_object3d_add(scene, ground);
}

/* function initMisc() { ... } */
static void init_misc(void) {
    /* renderer = new THREE.WebGLRenderer( { antialias: true } );
       renderer.setPixelRatio( window.devicePixelRatio );
       renderer.setSize( window.innerWidth, window.innerHeight );
       renderer.setAnimationLoop( animate );
       renderer.shadowMap.enabled = true;
       renderer.shadowMap.type = THREE.VSMShadowMap; */
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: VSM shadows");
    renderer->shadowMap.enabled = true;
    renderer->shadowMap.type = getenv("PCF") ? TRI_PCF_SHADOW_MAP : TRI_VSM_SHADOW_MAP;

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

/* Stand-in for the lil-gui panel: 1 cycles shadow.radius, 2 cycles shadow.blurSamples. */
static void on_key_down(const TriEvent* event, void* user) {
    (void)user;
    static const float radii[] = { 4, 8, 16, 0, 1, 2 };
    static const int samples[] = { 8, 16, 25, 1, 2, 4 };
    static int r = 0, s = 0;
    if (event->type != TRI_EVENT_KEY_DOWN) return;
    if (event->keyCode == '1') {
        r = (r + 1) % 6;
        spotLight->shadow->radius = dirLight->shadow->radius = radii[r];
    } else if (event->keyCode == '2') {
        s = (s + 1) % 6;
        spotLight->shadow->blurSamples = dirLight->shadow->blurSamples = samples[s];
    }
}

/* function onWindowResize() { ... } */
static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

/* function animate( time ) { ... } */
static void animate(double time, void* user) {
    (void)user;
    tri_timer_update(&timer, time);
    float delta = tri_timer_get_delta(&timer);

    torusKnot->rotation.x += 0.25f * delta;
    torusKnot->rotation.y += 0.5f * delta;
    torusKnot->rotation.z += 1 * delta;

    dirGroup->rotation.y += 0.7f * delta;
    dirLight->position.z = 17 + sinf((float)(time * 0.001)) * 5;

    tri_renderer_render(renderer, scene, camera);

    tri_stats_update(stats);
}

int main(void) {
    init_scene();
    init_misc();
    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_window_add_event_listener(on_key_down, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
