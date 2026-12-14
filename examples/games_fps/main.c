/*
    games_fps -- three.js example "games_fps", ported to trident.
    https://threejs.org/examples/#games_fps

    A first-person collision demo: click to lock the pointer, look with the mouse, move with
    WASD, jump with Space, and click to throw balls (hold longer to throw harder). The player
    is a Capsule and the balls are Spheres, both colliding against an Octree built from the
    level's triangles. Press O to toggle the OctreeHelper (the lil-gui "debug" checkbox in
    three.js).

    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include <math.h>
#include <string.h>

/* const timer = new THREE.Timer(); */
static TriTimer timer;
static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriStats* stats;

#define GRAVITY 30.0f
#define NUM_SPHERES 100
#define SPHERE_RADIUS 0.2f
#define STEPS_PER_FRAME 5

typedef struct Sphere {
    TriMesh*   mesh;
    TriSphere  collider;
    TriVector3 velocity;
} Sphere;

static Sphere spheres[NUM_SPHERES];
static int sphereIdx = 0;

static TriOctree* worldOctree;
static TriLineSegments* helper;
static TriCapsule playerCollider;
static TriVector3 playerVelocity;
static TriVector3 playerDirection;
static bool playerOnFloor = false;
static double mouseTime = 0;

/* const keyStates = {}; keyed by KeyboardEvent.code */
#define MAX_KEYS 32
static struct { char code[24]; bool down; } keyStates[MAX_KEYS];
static int keyCount;

static void set_key_state(const char* code, bool down) {
    if (!code || !code[0]) return;
    for (int i = 0; i < keyCount; i++)
        if (strcmp(keyStates[i].code, code) == 0) { keyStates[i].down = down; return; }
    if (keyCount == MAX_KEYS) return;
    strncpy(keyStates[keyCount].code, code, sizeof(keyStates[keyCount].code) - 1);
    keyStates[keyCount++].down = down;
}

static bool key_state(const char* code) {
    for (int i = 0; i < keyCount; i++)
        if (strcmp(keyStates[i].code, code) == 0) return keyStates[i].down;
    return false;
}

static void throw_ball(void);

static void on_event(const TriEvent* event, void* user) {
    (void)user;
    switch (event->type) {
    /* document.addEventListener( 'keydown', ( event ) => { keyStates[ event.code ] = true; } ); */
    case TRI_EVENT_KEY_DOWN:
        set_key_state(event->code, true);
        /* stand-in for the lil-gui "debug" checkbox */
        if (event->code && strcmp(event->code, "KeyO") == 0 && !event->repeat && helper) helper->visible = !helper->visible;
        break;
    /* document.addEventListener( 'keyup', ( event ) => { keyStates[ event.code ] = false; } ); */
    case TRI_EVENT_KEY_UP:
        set_key_state(event->code, false);
        break;
    /* container.addEventListener( 'mousedown', () => {
           document.body.requestPointerLock();
           mouseTime = performance.now();
       } ); */
    case TRI_EVENT_POINTER_DOWN:
        tri_document_request_pointer_lock();
        mouseTime = tri_performance_now();
        break;
    /* document.addEventListener( 'mouseup', () => {
           if ( document.pointerLockElement !== null ) throwBall();
       } ); */
    case TRI_EVENT_POINTER_UP:
        if (tri_document_pointer_locked()) throw_ball();
        break;
    /* document.body.addEventListener( 'mousemove', ( event ) => {
           if ( document.pointerLockElement === document.body ) {
               camera.rotation.y -= event.movementX / 500;
               camera.rotation.x -= event.movementY / 500;
           }
       } ); */
    case TRI_EVENT_POINTER_MOVE:
        if (tri_document_pointer_locked()) {
            camera->rotation.y -= event->movementX / 500;
            camera->rotation.x -= event->movementY / 500;
        }
        break;
    default:
        break;
    }
}

/* function onWindowResize() { ... } */
static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

/* function throwBall() { ... } */
static void throw_ball(void) {
    Sphere* sphere = &spheres[sphereIdx];

    /* camera.getWorldDirection( playerDirection ); */
    playerDirection = tri_object3d_get_world_direction(camera);

    /* sphere.collider.center.copy( playerCollider.end ).addScaledVector( playerDirection, playerCollider.radius * 1.5 ); */
    sphere->collider.center = tri_vec3_add_scaled_vector(playerCollider.end, playerDirection, playerCollider.radius * 1.5f);

    /* throw the ball with more force if we hold the button longer, and if we move forward
       const impulse = 15 + 30 * ( 1 - Math.exp( ( mouseTime - performance.now() ) * 0.001 ) ); */
    float impulse = 15 + 30 * (1 - (float)exp((mouseTime - tri_performance_now()) * 0.001));

    /* sphere.velocity.copy( playerDirection ).multiplyScalar( impulse );
       sphere.velocity.addScaledVector( playerVelocity, 2 ); */
    sphere->velocity = tri_vec3_multiply_scalar(playerDirection, impulse);
    sphere->velocity = tri_vec3_add_scaled_vector(sphere->velocity, playerVelocity, 2);

    sphereIdx = (sphereIdx + 1) % NUM_SPHERES;
}

/* function playerCollisions() { ... } */
static void player_collisions(void) {
    TriOctreeResult result = tri_octree_capsule_intersect(worldOctree, playerCollider);

    playerOnFloor = false;

    if (result.hit) {
        /* determine if the surface we bumped into is something we can stand on */
        playerOnFloor = result.normal.y >= 0.15f; /* allow slopes up to ~81° but ignore sheer vertical walls */

        if (!playerOnFloor) {
            playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, result.normal, -tri_vec3_dot(result.normal, playerVelocity));
        }

        if (result.depth >= 1e-10f) {
            tri_capsule_translate(&playerCollider, tri_vec3_multiply_scalar(result.normal, result.depth));
        }
    }
}

/* function updatePlayer( deltaTime ) { ... } */
static void update_player(float deltaTime) {
    float damping = expf(-4 * deltaTime) - 1;

    if (!playerOnFloor) {
        playerVelocity.y -= GRAVITY * deltaTime;

        /* small air resistance */
        damping *= 0.1f;
    }

    playerVelocity = tri_vec3_add_scaled_vector(playerVelocity, playerVelocity, damping);

    TriVector3 deltaPosition = tri_vec3_multiply_scalar(playerVelocity, deltaTime);
    tri_capsule_translate(&playerCollider, deltaPosition);

    player_collisions();

    camera->position = playerCollider.end;
}

/* function playerSphereCollision( sphere ) { ... } */
static void player_sphere_collision(Sphere* sphere) {
    TriVector3 center = tri_vec3_multiply_scalar(tri_vec3_add(playerCollider.start, playerCollider.end), 0.5f);

    TriVector3* sphere_center = &sphere->collider.center;

    float r = playerCollider.radius + sphere->collider.radius;
    float r2 = r * r;

    /* approximation: player = 3 spheres */
    TriVector3 points[3] = { playerCollider.start, playerCollider.end, center };
    for (int i = 0; i < 3; i++) {
        TriVector3 point = points[i];
        float d2 = tri_vec3_distance_to_squared(point, *sphere_center);

        if (d2 < r2) {
            TriVector3 normal = tri_vec3_normalize(tri_vec3_sub(point, *sphere_center));
            TriVector3 v1 = tri_vec3_multiply_scalar(normal, tri_vec3_dot(normal, playerVelocity));
            TriVector3 v2 = tri_vec3_multiply_scalar(normal, tri_vec3_dot(normal, sphere->velocity));

            playerVelocity = tri_vec3_sub(tri_vec3_add(playerVelocity, v2), v1);
            sphere->velocity = tri_vec3_sub(tri_vec3_add(sphere->velocity, v1), v2);

            float d = (r - sqrtf(d2)) / 2;
            *sphere_center = tri_vec3_add_scaled_vector(*sphere_center, normal, -d);
        }
    }
}

/* function spheresCollisions() { ... } */
static void spheres_collisions(void) {
    for (int i = 0; i < NUM_SPHERES; i++) {
        Sphere* s1 = &spheres[i];

        for (int j = i + 1; j < NUM_SPHERES; j++) {
            Sphere* s2 = &spheres[j];

            float d2 = tri_vec3_distance_to_squared(s1->collider.center, s2->collider.center);
            float r = s1->collider.radius + s2->collider.radius;
            float r2 = r * r;

            if (d2 < r2) {
                TriVector3 normal = tri_vec3_normalize(tri_vec3_sub(s1->collider.center, s2->collider.center));
                TriVector3 v1 = tri_vec3_multiply_scalar(normal, tri_vec3_dot(normal, s1->velocity));
                TriVector3 v2 = tri_vec3_multiply_scalar(normal, tri_vec3_dot(normal, s2->velocity));

                s1->velocity = tri_vec3_sub(tri_vec3_add(s1->velocity, v2), v1);
                s2->velocity = tri_vec3_sub(tri_vec3_add(s2->velocity, v1), v2);

                float d = (r - sqrtf(d2)) / 2;

                s1->collider.center = tri_vec3_add_scaled_vector(s1->collider.center, normal, d);
                s2->collider.center = tri_vec3_add_scaled_vector(s2->collider.center, normal, -d);
            }
        }
    }
}

/* function updateSpheres( deltaTime ) { ... } */
static void update_spheres(float deltaTime) {
    for (int i = 0; i < NUM_SPHERES; i++) {
        Sphere* sphere = &spheres[i];

        sphere->collider.center = tri_vec3_add_scaled_vector(sphere->collider.center, sphere->velocity, deltaTime);

        TriOctreeResult result = tri_octree_sphere_intersect(worldOctree, sphere->collider);

        if (result.hit) {
            sphere->velocity = tri_vec3_add_scaled_vector(sphere->velocity, result.normal,
                                                          -tri_vec3_dot(result.normal, sphere->velocity) * 1.5f);
            sphere->collider.center = tri_vec3_add(sphere->collider.center, tri_vec3_multiply_scalar(result.normal, result.depth));
        } else {
            sphere->velocity.y -= GRAVITY * deltaTime;
        }

        float damping = expf(-1.5f * deltaTime) - 1;
        sphere->velocity = tri_vec3_add_scaled_vector(sphere->velocity, sphere->velocity, damping);

        player_sphere_collision(sphere);
    }

    spheres_collisions();

    for (int i = 0; i < NUM_SPHERES; i++) spheres[i].mesh->position = spheres[i].collider.center;
}

/* function getForwardVector() { ... } */
static TriVector3 get_forward_vector(void) {
    playerDirection = tri_object3d_get_world_direction(camera);
    playerDirection.y = 0;
    playerDirection = tri_vec3_normalize(playerDirection);

    return playerDirection;
}

/* function getSideVector() { ... } */
static TriVector3 get_side_vector(void) {
    playerDirection = tri_object3d_get_world_direction(camera);
    playerDirection.y = 0;
    playerDirection = tri_vec3_normalize(playerDirection);
    playerDirection = tri_vec3_cross(playerDirection, camera->up);

    return playerDirection;
}

/* function controls( deltaTime ) { ... } */
static void controls(float deltaTime) {
    /* gives a bit of air control */
    float speedDelta = deltaTime * (playerOnFloor ? 25 : 8);

    if (key_state("KeyW")) playerVelocity = tri_vec3_add(playerVelocity, tri_vec3_multiply_scalar(get_forward_vector(), speedDelta));
    if (key_state("KeyS")) playerVelocity = tri_vec3_add(playerVelocity, tri_vec3_multiply_scalar(get_forward_vector(), -speedDelta));
    if (key_state("KeyA")) playerVelocity = tri_vec3_add(playerVelocity, tri_vec3_multiply_scalar(get_side_vector(), -speedDelta));
    if (key_state("KeyD")) playerVelocity = tri_vec3_add(playerVelocity, tri_vec3_multiply_scalar(get_side_vector(), speedDelta));

    if (playerOnFloor) {
        if (key_state("Space")) playerVelocity.y = 15;
    }
}

/* gltf.scene.traverse( child => { ... } ) */
static void setup_child(TriObject3D* child, void* user) {
    (void)user;
    if (child->objectType == TRI_MESH) {
        child->castShadow = true;
        child->receiveShadow = true;

        TriMesh* mesh = (TriMesh*)child;
        TriMeshStandardMaterial* material = (TriMeshStandardMaterial*)mesh->material;
        if (material->materialType == TRI_MESH_STANDARD_MATERIAL && material->map) material->map->anisotropy = 4;
    }
}

/* function teleportPlayerIfOob() { ... } */
static void teleport_player_if_oob(void) {
    if (camera->position.y <= -25) {
        playerCollider.start = tri_vec3(0, 0.35f, 0);
        playerCollider.end = tri_vec3(0, 1, 0);
        playerCollider.radius = 0.35f;
        camera->position = playerCollider.end;
        camera->rotation = tri_euler(0, 0, 0, camera->rotation.order);
    }
}

/* function animate() { ... } */
static void animate(double time, void* user) {
    (void)user;
    tri_timer_update(&timer, time);

    float deltaTime = fminf(0.05f, tri_timer_get_delta(&timer)) / STEPS_PER_FRAME;

    /* we look for collisions in substeps to mitigate the risk of
       an object traversing another too quickly for detection. */
    for (int i = 0; i < STEPS_PER_FRAME; i++) {
        controls(deltaTime);
        update_player(deltaTime);
        update_spheres(deltaTime);
        teleport_player_if_oob();
    }

    tri_renderer_render(renderer, scene, camera);

    tri_stats_update(stats);
}

int main(void) {
    timer = tri_timer();

    /* const scene = new THREE.Scene();
       scene.background = new THREE.Color( 0x88ccee );
       scene.fog = new THREE.Fog( 0x88ccee, 0, 50 ); */
    scene = tri_scene_new();
    scene->background = tri_color_hex(0x88ccee);
    scene->hasBackground = true;
    scene->fog = tri_fog(0x88ccee, 0, 50);

    /* const camera = new THREE.PerspectiveCamera( 70, window.innerWidth / window.innerHeight, 0.1, 1000 );
       camera.rotation.order = 'YXZ'; */
    camera = tri_perspective_camera_new(70, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.1f, 1000);
    camera->rotation.order = TRI_EULER_YXZ;

    /* const fillLight1 = new THREE.HemisphereLight( 0x8dc1de, 0x00668d, 1.5 );
       fillLight1.position.set( 2, 1, 1 );
       scene.add( fillLight1 ); */
    TriHemisphereLight* fillLight1 = tri_hemisphere_light_new(0x8dc1de, 0x00668d, 1.5f);
    fillLight1->position = tri_vec3(2, 1, 1);
    tri_object3d_add(scene, fillLight1);

    /* const directionalLight = new THREE.DirectionalLight( 0xffffff, 2.5 );
       directionalLight.position.set( - 5, 25, - 1 );
       directionalLight.castShadow = true;
       directionalLight.shadow.camera.near = 0.01;
       directionalLight.shadow.camera.far = 500;
       directionalLight.shadow.camera.right = 30;
       directionalLight.shadow.camera.left = - 30;
       directionalLight.shadow.camera.top	= 30;
       directionalLight.shadow.camera.bottom = - 30;
       directionalLight.shadow.mapSize.width = 1024;
       directionalLight.shadow.mapSize.height = 1024;
       directionalLight.shadow.radius = 4;
       directionalLight.shadow.bias = - 0.00006;
       scene.add( directionalLight ); */
    TriDirectionalLight* directionalLight = tri_directional_light_new(0xffffff, 2.5f);
    directionalLight->position = tri_vec3(-5, 25, -1);
    directionalLight->castShadow = true;
    TriOrthographicCamera* shadowCamera = (TriOrthographicCamera*)directionalLight->shadow->camera;
    shadowCamera->near = 0.01f;
    shadowCamera->far = 500;
    shadowCamera->right = 30;
    shadowCamera->left = -30;
    shadowCamera->top = 30;
    shadowCamera->bottom = -30;
    directionalLight->shadow->mapSize = tri_vec2(1024, 1024);
    directionalLight->shadow->radius = 4;
    directionalLight->shadow->bias = -0.00006f;
    tri_object3d_add(scene, directionalLight);

    /* const renderer = new THREE.WebGLRenderer( { antialias: true } );
       renderer.setPixelRatio( window.devicePixelRatio );
       renderer.setSize( window.innerWidth, window.innerHeight );
       renderer.setAnimationLoop( animate );
       renderer.shadowMap.enabled = true;
       renderer.shadowMap.type = THREE.VSMShadowMap;
       renderer.toneMapping = THREE.ACESFilmicToneMapping; */
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: games_fps (click to play, WASD + Space, O: octree)");
    renderer->shadowMap.enabled = true;
    renderer->shadowMap.type = TRI_VSM_SHADOW_MAP;
    renderer->toneMapping = TRI_ACES_FILMIC_TONE_MAPPING;

    /* const stats = new Stats(); */
    stats = tri_stats_new();

    /* const sphereGeometry = new THREE.IcosahedronGeometry( SPHERE_RADIUS, 5 );
       const sphereMaterial = new THREE.MeshLambertMaterial( { color: 0xdede8d } ); */
    TriBufferGeometry* sphereGeometry = tri_icosahedron_geometry_new(SPHERE_RADIUS, 5);
    TriMeshLambertMaterial* sphereMaterial = tri_mesh_lambert_material_new();
    sphereMaterial->color = tri_color_hex(0xdede8d);

    /* for ( let i = 0; i < NUM_SPHERES; i ++ ) { ... } */
    for (int i = 0; i < NUM_SPHERES; i++) {
        TriMesh* sphere = tri_mesh_new(sphereGeometry, sphereMaterial);
        sphere->castShadow = true;
        sphere->receiveShadow = true;

        tri_object3d_add(scene, sphere);

        spheres[i].mesh = sphere;
        spheres[i].collider = tri_sphere(tri_vec3(0, -100, 0), SPHERE_RADIUS);
        spheres[i].velocity = tri_vec3(0, 0, 0);
    }

    /* const worldOctree = new Octree();
       const playerCollider = new Capsule( new THREE.Vector3( 0, 0.35, 0 ), new THREE.Vector3( 0, 1, 0 ), 0.35 ); */
    worldOctree = tri_octree_new();
    playerCollider = tri_capsule(tri_vec3(0, 0.35f, 0), tri_vec3(0, 1, 0), 0.35f);

    tri_window_add_event_listener(on_event, NULL);
    tri_window_add_resize_listener(on_window_resize, NULL);

    /* const loader = new GLTFLoader().setPath( './models/gltf/' );
       loader.load( 'collision-world.glb', ( gltf ) => { ... } ); */
    TriGLTF* gltf = tri_gltf_loader_load("models/gltf/collision-world.glb");
    if (gltf) {
        tri_object3d_add(scene, gltf->scene);

        tri_octree_from_graph_node(worldOctree, gltf->scene);

        tri_object3d_traverse(gltf->scene, setup_child, NULL);

        /* const helper = new OctreeHelper( worldOctree );
           helper.visible = false;
           scene.add( helper ); */
        helper = tri_octree_helper_new(worldOctree, 0xffff00);
        helper->visible = false;
        tri_object3d_add(scene, helper);
    }

    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
