/*
    postprocessing_unreal_bloom -- three.js example "webgl_postprocessing_unreal_bloom",
    ported to trident.
    https://threejs.org/examples/#webgl_postprocessing_unreal_bloom

    An animated glTF ion drive rendered through an EffectComposer: RenderPass, then
    UnrealBloomPass (bright-pass, five blurred mips, additive composite), then OutputPass
    (ACES tone mapping and sRGB). Drag to orbit, scroll to zoom.

    The original uses a lil-gui panel; here the keyboard does:
        T / G   threshold +/- 0.05        S / X   strength +/- 0.1
        R / F   radius +/- 0.05           E / D   exposure +/- 0.05

    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include <math.h>
#include <stdio.h>

static TriPerspectiveCamera* camera;
static TriStats* stats;
static TriEffectComposer* composer;
static TriRenderer* renderer;
static TriAnimationMixer* mixer;
static TriTimer timer;
static TriUnrealBloomPass* bloomPass;

/* const params = { threshold: 0, strength: 1, radius: 0.5, exposure: 1 }; */
static struct { float threshold, strength, radius, exposure; } params = { 0, 1, 0.5f, 1 };

static float clampf(float v, float lo, float hi) { return fminf(hi, fmaxf(lo, v)); }

/* bloomFolder.add( params, 'threshold', 0.0, 1.0 ).onChange( ... ) and friends */
static void on_key(const TriEvent* e, void* user) {
    (void)user;
    if (e->type != TRI_EVENT_KEY_DOWN) return;
    switch (e->keyCode) {
    case 'T': case 'G': params.threshold = clampf(params.threshold + (e->keyCode == 'T' ? 0.05f : -0.05f), 0, 1); break;
    case 'S': case 'X': params.strength = clampf(params.strength + (e->keyCode == 'S' ? 0.1f : -0.1f), 0, 3); break;
    case 'R': case 'F': params.radius = clampf(params.radius + (e->keyCode == 'R' ? 0.05f : -0.05f), 0, 1); break;
    case 'E': case 'D': params.exposure = clampf(params.exposure + (e->keyCode == 'E' ? 0.05f : -0.05f), 0.1f, 2); break;
    default: return;
    }
    bloomPass->threshold = params.threshold;
    bloomPass->strength = params.strength;
    bloomPass->radius = params.radius;
    renderer->toneMappingExposure = powf(params.exposure, 4.0f);
    printf("threshold %.2f strength %.1f radius %.2f exposure %.2f\n", params.threshold, params.strength, params.radius, params.exposure);
}

/* function onWindowResize() { ... } */
static void on_window_resize(void* user) {
    (void)user;
    int width = tri_window_inner_width(), height = tri_window_inner_height();
    camera->aspect = (float)width / (float)height;
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, width, height);
    tri_effect_composer_set_size(composer, width, height);
}

/* function animate() {
       timer.update();
       const delta = timer.getDelta();
       mixer.update( delta );
       stats.update();
       composer.render();
   } */
static void animate(double time, void* user) {
    (void)user;
    tri_timer_update(&timer, time);
    double delta = tri_timer_get_delta(&timer);
    tri_animation_mixer_update(mixer, delta);
    tri_stats_update(stats);
    tri_effect_composer_render(composer, delta);
}

int main(void) {
    timer = tri_timer();

    /* const scene = new THREE.Scene();
       camera = new THREE.PerspectiveCamera( 40, window.innerWidth / window.innerHeight, 1, 100 );
       camera.position.set( - 5, 2.5, - 3.5 );
       scene.add( camera ); */
    TriScene* scene = tri_scene_new();
    camera = tri_perspective_camera_new(40, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 1, 100);
    camera->position = tri_vec3(-5, 2.5f, -3.5f);
    tri_object3d_add(scene, camera);

    /* scene.add( new THREE.AmbientLight( 0xcccccc ) ); */
    tri_object3d_add(scene, tri_ambient_light_new(0xcccccc, 1));

    /* const pointLight = new THREE.PointLight( 0xffffff, 100 );
       camera.add( pointLight ); */
    TriPointLight* pointLight = tri_point_light_new(0xffffff, 100, 0, 2);
    tri_object3d_add(camera, pointLight);

    /* const gltf = await loader.loadAsync( 'models/gltf/PrimaryIonDrive.glb' );
       const model = gltf.scene;
       scene.add( model ); */
    TriGLTF* gltf = tri_gltf_loader_load("models/gltf/PrimaryIonDrive.glb");
    if (!gltf) return 1;
    TriGroup* model = gltf->scene;
    tri_object3d_add(scene, model);

    /* mixer = new THREE.AnimationMixer( model );
       const clip = gltf.animations[ 0 ];
       mixer.clipAction( clip.optimize() ).play(); */
    mixer = tri_animation_mixer_new(model);
    TriAnimationClip* clip = gltf->animations[0];
    tri_animation_action_play(tri_animation_mixer_clip_action(mixer, tri_animation_clip_optimize(clip), NULL));

    /* renderer = new THREE.WebGLRenderer( { antialias: true } );
       renderer.setPixelRatio( window.devicePixelRatio );
       renderer.setSize( window.innerWidth, window.innerHeight );
       renderer.setAnimationLoop( animate );   // (last, in main)
       renderer.toneMapping = THREE.ACESFilmicToneMapping; */
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    renderer->toneMapping = TRI_ACES_FILMIC_TONE_MAPPING;

    /* const renderScene = new RenderPass( scene, camera ); */
    TriRenderPass* renderScene = tri_render_pass_new(scene, camera);

    /* const bloomPass = new UnrealBloomPass( new THREE.Vector2( window.innerWidth, window.innerHeight ), 1.5, 0.4, 0.85 );
       bloomPass.threshold = params.threshold;
       bloomPass.strength = params.strength;
       bloomPass.radius = params.radius; */
    bloomPass = tri_unreal_bloom_pass_new(tri_vec2((float)tri_window_inner_width(), (float)tri_window_inner_height()), 1.5f, 0.4f, 0.85f);
    bloomPass->threshold = params.threshold;
    bloomPass->strength = params.strength;
    bloomPass->radius = params.radius;

    /* const outputPass = new OutputPass(); */
    TriOutputPass* outputPass = tri_output_pass_new();

    /* composer = new EffectComposer( renderer );
       composer.addPass( renderScene );
       composer.addPass( bloomPass );
       composer.addPass( outputPass ); */
    composer = tri_effect_composer_new(renderer, NULL);
    tri_effect_composer_add_pass(composer, renderScene);
    tri_effect_composer_add_pass(composer, bloomPass);
    tri_effect_composer_add_pass(composer, outputPass);

    stats = tri_stats_new();

    /* const controls = new OrbitControls( camera, renderer.domElement );
       controls.maxPolarAngle = Math.PI * 0.5;
       controls.minDistance = 3;
       controls.maxDistance = 8; */
    TriOrbitControls* controls = tri_orbit_controls_new(camera);
    controls->maxPolarAngle = TRI_PI * 0.5f;
    controls->minDistance = 3;
    controls->maxDistance = 8;

    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_window_add_event_listener(on_key, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
