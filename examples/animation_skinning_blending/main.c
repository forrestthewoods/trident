/*
    animation_skinning_blending -- three.js example "webgl_animation_skinning_blending",
    ported to trident.
    https://threejs.org/examples/#webgl_animation_skinning_blending

    A skinned soldier (glTF) with idle, walk and run clips played together by an
    AnimationMixer, blended by weight and cross-faded with time warping.

    The original drives everything from a lil-gui panel; here the keyboard does:
        1  from walk to idle      2  from idle to walk
        3  from walk to run       4  from run to walk
        M  show model             K  show skeleton
        A  activate all           D  deactivate all
        P  pause/continue         N  make single step
        +/- general speed (time scale)
        C  toggle "use default duration" (custom duration is 3.5 s)

    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include <math.h>
#include <stdio.h>

static TriScene* scene;
static TriRenderer* renderer;
static TriPerspectiveCamera* camera;
static TriStats* stats;
static TriGroup* model;
static TriSkeletonHelper* skeleton;
static TriAnimationMixer* mixer;
static TriTimer timer;

static TriAnimationAction *idleAction, *walkAction, *runAction;
static double idleWeight, walkWeight, runWeight;
static TriAnimationAction* actions[3];

static bool singleStepMode = false;
static double sizeOfNextStep = 0;

/* settings = { ... } (the lil-gui values) */
static struct {
    bool showModel, showSkeleton;
    double modifyStepSize;
    bool useDefaultDuration;
    double setCustomDuration;
    double modifyIdleWeight, modifyWalkWeight, modifyRunWeight;
    double modifyTimeScale;
} settings = { true, false, 0.05, true, 3.5, 0.0, 1.0, 0.0, 1.0 };

/* function setWeight( action, weight ) {
       action.enabled = true;
       action.setEffectiveTimeScale( 1 );
       action.setEffectiveWeight( weight );
   } */
static void set_weight(TriAnimationAction* action, double weight) {
    action->enabled = true;
    tri_animation_action_set_effective_time_scale(action, 1);
    tri_animation_action_set_effective_weight(action, weight);
}

static void activate_all_actions(void) {
    set_weight(idleAction, settings.modifyIdleWeight);
    set_weight(walkAction, settings.modifyWalkWeight);
    set_weight(runAction, settings.modifyRunWeight);
    for (int i = 0; i < 3; i++) tri_animation_action_play(actions[i]);
}

static void deactivate_all_actions(void) {
    for (int i = 0; i < 3; i++) tri_animation_action_stop(actions[i]);
}

static void pause_all_actions(void) { for (int i = 0; i < 3; i++) actions[i]->paused = true; }
static void unpause_all_actions(void) { for (int i = 0; i < 3; i++) actions[i]->paused = false; }

static void pause_continue(void) {
    if (singleStepMode) {
        singleStepMode = false;
        unpause_all_actions();
    } else {
        if (idleAction->paused) unpause_all_actions();
        else pause_all_actions();
    }
}

static void to_single_step_mode(void) {
    unpause_all_actions();
    singleStepMode = true;
    sizeOfNextStep = settings.modifyStepSize;
}

/* function executeCrossFade( startAction, endAction, duration ) {
       setWeight( endAction, 1 );
       endAction.time = 0;
       startAction.crossFadeTo( endAction, duration, true );
   } */
static void execute_cross_fade(TriAnimationAction* startAction, TriAnimationAction* endAction, double duration) {
    set_weight(endAction, 1);
    endAction->time = 0;
    tri_animation_action_cross_fade_to(startAction, endAction, duration, true);
}

/* function synchronizeCrossFade( startAction, endAction, duration ) {
       mixer.addEventListener( 'loop', onLoopFinished );
       function onLoopFinished( event ) {
           if ( event.action === startAction ) {
               mixer.removeEventListener( 'loop', onLoopFinished );
               executeCrossFade( startAction, endAction, duration );
           }
       }
   } */
static struct { TriAnimationAction *start, *end; double duration; } pendingFade;

static void on_loop_finished(const TriAnimationEvent* event, void* user) {
    (void)user;
    if (event->action == pendingFade.start) {
        tri_animation_mixer_remove_event_listener(mixer, "loop", on_loop_finished, NULL);
        execute_cross_fade(pendingFade.start, pendingFade.end, pendingFade.duration);
    }
}

static void synchronize_cross_fade(TriAnimationAction* startAction, TriAnimationAction* endAction, double duration) {
    pendingFade.start = startAction;
    pendingFade.end = endAction;
    pendingFade.duration = duration;
    tri_animation_mixer_add_event_listener(mixer, "loop", on_loop_finished, NULL);
}

static void prepare_cross_fade(TriAnimationAction* startAction, TriAnimationAction* endAction, double defaultDuration) {
    double duration = settings.useDefaultDuration ? defaultDuration : settings.setCustomDuration;
    singleStepMode = false;
    unpause_all_actions();
    /* If the current action is 'idle' (duration 4 sec), execute the crossfade immediately;
       else wait until the current action has finished its current loop */
    if (startAction == idleAction) execute_cross_fade(startAction, endAction, duration);
    else synchronize_cross_fade(startAction, endAction, duration);
}

/* updateCrossFadeControls(): which crossfades the panel allows right now */
static bool can_fade(int which) {
    if (idleWeight == 1 && walkWeight == 0 && runWeight == 0) return which == 1;
    if (idleWeight == 0 && walkWeight == 1 && runWeight == 0) return which == 0 || which == 2;
    if (idleWeight == 0 && walkWeight == 0 && runWeight == 1) return which == 3;
    return false;
}

static void on_key(const TriEvent* e, void* user) {
    (void)user;
    if (e->type != TRI_EVENT_KEY_DOWN || !mixer) return;
    switch (e->keyCode) {
    case '1': if (can_fade(0)) prepare_cross_fade(walkAction, idleAction, 1.0); break;
    case '2': if (can_fade(1)) prepare_cross_fade(idleAction, walkAction, 0.5); break;
    case '3': if (can_fade(2)) prepare_cross_fade(walkAction, runAction, 2.5); break;
    case '4': if (can_fade(3)) prepare_cross_fade(runAction, walkAction, 5.0); break;
    case 'M': settings.showModel = !settings.showModel; model->visible = settings.showModel; break;
    case 'K': settings.showSkeleton = !settings.showSkeleton; skeleton->visible = settings.showSkeleton; break;
    case 'A': activate_all_actions(); break;
    case 'D': deactivate_all_actions(); break;
    case 'P': pause_continue(); break;
    case 'N': to_single_step_mode(); break;
    case 'C': settings.useDefaultDuration = !settings.useDefaultDuration; break;
    case '=': case '+': case '-': {
        double s = settings.modifyTimeScale + (e->keyCode == '-' ? -0.1 : 0.1);
        settings.modifyTimeScale = fmin(1.5, fmax(0.0, s));
        mixer->timeScale = settings.modifyTimeScale; /* modifyTimeScale( speed ) */
        printf("time scale %.1f\n", settings.modifyTimeScale);
        break;
    }
    default: break;
    }
}

static void cast_shadow_if_mesh(TriObject3D* object, void* user) {
    (void)user;
    if (object->objectType == TRI_MESH || object->objectType == TRI_SKINNED_MESH) object->castShadow = true;
}

static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

static void animate(double time, void* user) {
    (void)user;
    tri_timer_update(&timer, time);

    idleWeight = tri_animation_action_get_effective_weight(idleAction);
    walkWeight = tri_animation_action_get_effective_weight(walkAction);
    runWeight = tri_animation_action_get_effective_weight(runAction);
    /* updateWeightSliders() */
    settings.modifyIdleWeight = idleWeight;
    settings.modifyWalkWeight = walkWeight;
    settings.modifyRunWeight = runWeight;

    /* let mixerUpdateDelta = timer.getDelta();
       if ( singleStepMode ) { mixerUpdateDelta = sizeOfNextStep; sizeOfNextStep = 0; } */
    double mixerUpdateDelta = tri_timer_get_delta(&timer);
    if (singleStepMode) {
        mixerUpdateDelta = sizeOfNextStep;
        sizeOfNextStep = 0;
    }
    tri_animation_mixer_update(mixer, mixerUpdateDelta);
    tri_renderer_render(renderer, scene, camera);
    tri_stats_update(stats);
}

int main(void) {
    /* camera = new THREE.PerspectiveCamera( 45, window.innerWidth / window.innerHeight, 1, 100 );
       camera.position.set( 1, 2, - 3 );
       camera.lookAt( 0, 1, 0 ); */
    camera = tri_perspective_camera_new(45, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 1, 100);
    camera->position = tri_vec3(1, 2, -3);
    tri_object3d_look_at(camera, 0, 1, 0);

    timer = tri_timer();

    /* scene = new THREE.Scene();
       scene.background = new THREE.Color( 0xa0a0a0 );
       scene.fog = new THREE.Fog( 0xa0a0a0, 10, 50 ); */
    scene = tri_scene_new();
    scene->background = tri_color_hex(0xa0a0a0);
    scene->hasBackground = true;
    scene->fog = tri_fog(0xa0a0a0, 10, 50);

    /* const hemiLight = new THREE.HemisphereLight( 0xffffff, 0x8d8d8d, 3 );
       hemiLight.position.set( 0, 20, 0 ); */
    TriHemisphereLight* hemiLight = tri_hemisphere_light_new(0xffffff, 0x8d8d8d, 3);
    hemiLight->position = tri_vec3(0, 20, 0);
    tri_object3d_add(scene, hemiLight);

    /* const dirLight = new THREE.DirectionalLight( 0xffffff, 3 );
       dirLight.position.set( - 3, 10, - 10 );
       dirLight.castShadow = true;
       dirLight.shadow.camera.top = 2; ... bottom = - 2; left = - 2; right = 2; near = 0.1; far = 40; */
    TriDirectionalLight* dirLight = tri_directional_light_new(0xffffff, 3);
    dirLight->position = tri_vec3(-3, 10, -10);
    dirLight->castShadow = true;
    TriOrthographicCamera* sc = (TriOrthographicCamera*)dirLight->shadow->camera;
    sc->top = 2;
    sc->bottom = -2;
    sc->left = -2;
    sc->right = 2;
    sc->near = 0.1f;
    sc->far = 40;
    tri_object3d_add(scene, dirLight);

    /* const mesh = new THREE.Mesh( new THREE.PlaneGeometry( 100, 100 ),
                                    new THREE.MeshPhongMaterial( { color: 0xcbcbcb, depthWrite: false } ) );
       mesh.rotation.x = - Math.PI / 2;
       mesh.receiveShadow = true; */
    TriMeshPhongMaterial* groundMaterial = tri_mesh_phong_material_new();
    groundMaterial->color = tri_color_hex(0xcbcbcb);
    groundMaterial->depthWrite = false;
    TriMesh* mesh = tri_mesh_new(tri_plane_geometry_new(100, 100, 1, 1), groundMaterial);
    mesh->rotation.x = -TRI_PI / 2;
    mesh->receiveShadow = true;
    tri_object3d_add(scene, mesh);

    /* loader.load( 'models/gltf/Soldier.glb', function ( gltf ) { ... } ) (synchronous here) */
    TriGLTF* gltf = tri_gltf_loader_load("models/gltf/Soldier.glb");
    if (!gltf) return 1;
    model = gltf->scene;
    tri_object3d_add(scene, model);

    /* model.traverse( function ( object ) { if ( object.isMesh ) object.castShadow = true; } ); */
    tri_object3d_traverse(model, cast_shadow_if_mesh, NULL);

    /* skeleton = new THREE.SkeletonHelper( model );
       skeleton.visible = false; */
    skeleton = tri_skeleton_helper_new(model);
    skeleton->visible = false;
    tri_object3d_add(scene, skeleton);

    /* const animations = gltf.animations;
       mixer = new THREE.AnimationMixer( model );
       idleAction = mixer.clipAction( animations[ 0 ] );
       walkAction = mixer.clipAction( animations[ 3 ] );
       runAction = mixer.clipAction( animations[ 1 ] ); */
    TriAnimationClip** animations = gltf->animations;
    mixer = tri_animation_mixer_new(model);
    idleAction = tri_animation_mixer_clip_action(mixer, animations[0], NULL);
    walkAction = tri_animation_mixer_clip_action(mixer, animations[3], NULL);
    runAction = tri_animation_mixer_clip_action(mixer, animations[1], NULL);
    actions[0] = idleAction;
    actions[1] = walkAction;
    actions[2] = runAction;
    activate_all_actions();

    /* renderer = new THREE.WebGLRenderer( { antialias: true } );
       renderer.setPixelRatio( window.devicePixelRatio );
       renderer.setSize( window.innerWidth, window.innerHeight );
       renderer.shadowMap.enabled = true; */
    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = true });
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    renderer->shadowMap.enabled = true;

    stats = tri_stats_new();
    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_window_add_event_listener(on_key, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
