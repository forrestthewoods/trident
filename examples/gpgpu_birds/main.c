/*
    gpgpu_birds -- three.js example "webgl_gpgpu_birds", ported to trident.
    https://threejs.org/examples/#webgl_gpgpu_birds

    1024 birds flocking (separation, alignment, cohesion) with the whole simulation on the
    GPU: GPUComputationRenderer keeps position and velocity in two ping-ponged 32x32 float
    render targets, and the bird vertex shader reads them to place and flap each bird.
    Move the pointer to scare the flock.

    The original uses a lil-gui panel; here the keyboard does:
        Q / A   separation +/- 1      W / S   alignment +/- 1      E / D   cohesion +/- 1

    The shaders are in birds.glsl (compiled to birds.glsl.h by tools/compile_shader_material.py).
    The original JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include "birds.glsl.h"
#include <math.h>
#include <stdio.h>

/* TEXTURE WIDTH FOR SIMULATION */
#define WIDTH 32
#define BIRDS (WIDTH * WIDTH)

/* Custom Geometry - using 3 triangles each. No UVs, no normals currently.
   class BirdGeometry extends THREE.BufferGeometry { ... } */
static TriBufferGeometry* bird_geometry_new(void) {
    TriBufferGeometry* geometry = tri_buffer_geometry_new();

    const int trianglesPerBird = 3;
    const int triangles = BIRDS * trianglesPerBird;
    const int points = triangles * 3;

    TriBufferAttribute* vertices = tri_buffer_attribute_new(NULL, points, 3);
    TriBufferAttribute* birdColors = tri_buffer_attribute_new(NULL, points, 3);
    TriBufferAttribute* references = tri_buffer_attribute_new(NULL, points, 2);
    TriBufferAttribute* birdVertex = tri_buffer_attribute_new(NULL, points, 1);

    tri_buffer_geometry_set_attribute(geometry, "position", vertices);
    tri_buffer_geometry_set_attribute(geometry, "birdColor", birdColors);
    tri_buffer_geometry_set_attribute(geometry, "reference", references);
    tri_buffer_geometry_set_attribute(geometry, "birdVertex", birdVertex);

    float* v = (float*)vertices->array;
    const float wingsSpan = 20;

    for (int f = 0; f < BIRDS; f++) {
        /* Body */
        const float body[9] = { 0, -0.0f, -20, 0, 4, -20, 0, 0, 30 };
        /* Wings */
        const float wing1[9] = { 0, 0, -15, -wingsSpan, 0, 0, 0, 0, 15 };
        const float wing2[9] = { 0, 0, 15, wingsSpan, 0, 0, 0, 0, -15 };
        for (int i = 0; i < 9; i++) *v++ = body[i];
        for (int i = 0; i < 9; i++) *v++ = wing1[i];
        for (int i = 0; i < 9; i++) *v++ = wing2[i];
    }

    float* colorArray = (float*)birdColors->array;
    float* referenceArray = (float*)references->array;
    float* birdVertexArray = (float*)birdVertex->array;
    for (int v = 0; v < triangles * 3; v++) {
        const int triangleIndex = v / 3;
        const int birdIndex = triangleIndex / trianglesPerBird;
        const float x = (float)(birdIndex % WIDTH) / WIDTH;
        const float y = (float)(birdIndex / WIDTH) / WIDTH;

        /* const c = new THREE.Color( 0x666666 + ~ ~ ( v / 9 ) / BIRDS * 0x666666 );
           (setHex floors the number) */
        const TriColor c = tri_color_hex((uint32_t)floor(0x666666 + (double)(v / 9) / BIRDS * 0x666666));

        colorArray[v * 3 + 0] = c.r;
        colorArray[v * 3 + 1] = c.g;
        colorArray[v * 3 + 2] = c.b;

        referenceArray[v * 2] = x;
        referenceArray[v * 2 + 1] = y;

        birdVertexArray[v] = (float)(v % 9);
    }

    tri_buffer_geometry_scale(geometry, 0.2f, 0.2f, 0.2f);
    return geometry;
}

static TriPerspectiveCamera* camera;
static TriScene* scene;
static TriRenderer* renderer;
static TriStats* stats;
static float mouseX = 0, mouseY = 0;

static float windowHalfX, windowHalfY;

#define BOUNDS 800.0f
#define BOUNDS_HALF (BOUNDS / 2)

static double last = 0;

static TriGPUComputationRenderer* gpuCompute;
static TriGPUComputationVariable* velocityVariable;
static TriGPUComputationVariable* positionVariable;
static TriShaderMaterial* positionUniforms;  /* positionVariable.material.uniforms */
static TriShaderMaterial* velocityUniforms;  /* velocityVariable.material.uniforms */
static TriShaderMaterial* birdUniforms;      /* the bird material's uniforms */

/* const effectController = { separation: 20.0, alignment: 20.0, cohesion: 20.0, freedom: 0.75 }; */
static struct { float separation, alignment, cohesion, freedom; } effectController = { 20.0f, 20.0f, 20.0f, 0.75f };

static void valuesChanger(void) {
    tri_shader_material_set_float(velocityUniforms, "separationDistance", effectController.separation);
    tri_shader_material_set_float(velocityUniforms, "alignmentDistance", effectController.alignment);
    tri_shader_material_set_float(velocityUniforms, "cohesionDistance", effectController.cohesion);
    tri_shader_material_set_float(velocityUniforms, "freedomFactor", effectController.freedom);
}

static void fillPositionTexture(TriTexture* texture) {
    float* theArray = (float*)texture->image.data;
    for (int k = 0, kl = WIDTH * WIDTH * 4; k < kl; k += 4) {
        const float x = (float)(tri_math_random() * BOUNDS - BOUNDS_HALF);
        const float y = (float)(tri_math_random() * BOUNDS - BOUNDS_HALF);
        const float z = (float)(tri_math_random() * BOUNDS - BOUNDS_HALF);
        theArray[k + 0] = x;
        theArray[k + 1] = y;
        theArray[k + 2] = z;
        theArray[k + 3] = 1;
    }
}

static void fillVelocityTexture(TriTexture* texture) {
    float* theArray = (float*)texture->image.data;
    for (int k = 0, kl = WIDTH * WIDTH * 4; k < kl; k += 4) {
        const float x = (float)(tri_math_random() - 0.5);
        const float y = (float)(tri_math_random() - 0.5);
        const float z = (float)(tri_math_random() - 0.5);
        theArray[k + 0] = x * 10;
        theArray[k + 1] = y * 10;
        theArray[k + 2] = z * 10;
        theArray[k + 3] = 1;
    }
}

static void initComputeRenderer(void) {
    /* gpuCompute = new GPUComputationRenderer( WIDTH, WIDTH, renderer ); */
    gpuCompute = tri_gpu_computation_renderer_new(WIDTH, WIDTH, renderer);

    TriTexture* dtPosition = tri_gpu_computation_renderer_create_texture(gpuCompute);
    TriTexture* dtVelocity = tri_gpu_computation_renderer_create_texture(gpuCompute);
    fillPositionTexture(dtPosition);
    fillVelocityTexture(dtVelocity);

    velocityVariable = tri_gpu_computation_renderer_add_variable(gpuCompute, "textureVelocity", &tri_shader_birds_velocity, dtVelocity);
    positionVariable = tri_gpu_computation_renderer_add_variable(gpuCompute, "texturePosition", &tri_shader_birds_position, dtPosition);

    TriGPUComputationVariable* deps[2] = { positionVariable, velocityVariable };
    tri_gpu_computation_renderer_set_variable_dependencies(gpuCompute, velocityVariable, deps, 2);
    tri_gpu_computation_renderer_set_variable_dependencies(gpuCompute, positionVariable, deps, 2);

    positionUniforms = positionVariable->material;
    velocityUniforms = velocityVariable->material;

    tri_shader_material_set_float(positionUniforms, "time", 0.0f);
    tri_shader_material_set_float(positionUniforms, "delta", 0.0f);
    tri_shader_material_set_float(velocityUniforms, "time", 1.0f);
    tri_shader_material_set_float(velocityUniforms, "delta", 0.0f);
    tri_shader_material_set_float(velocityUniforms, "testing", 1.0f);
    tri_shader_material_set_float(velocityUniforms, "separationDistance", 1.0f);
    tri_shader_material_set_float(velocityUniforms, "alignmentDistance", 1.0f);
    tri_shader_material_set_float(velocityUniforms, "cohesionDistance", 1.0f);
    tri_shader_material_set_float(velocityUniforms, "freedomFactor", 1.0f);
    tri_shader_material_set_vec3(velocityUniforms, "predator", tri_vec3(0, 0, 0));
    /* velocityVariable.material.defines.BOUNDS = BOUNDS.toFixed( 2 );  (in birds.glsl) */

    velocityVariable->wrapS = TRI_REPEAT_WRAPPING;
    velocityVariable->wrapT = TRI_REPEAT_WRAPPING;
    positionVariable->wrapS = TRI_REPEAT_WRAPPING;
    positionVariable->wrapT = TRI_REPEAT_WRAPPING;

    const char* error = tri_gpu_computation_renderer_init(gpuCompute);
    if (error != NULL) fprintf(stderr, "%s\n", error);
}

static void initBirds(void) {
    TriBufferGeometry* geometry = bird_geometry_new();

    /* For Vertex and Fragment
       birdUniforms = { color: 0xff2200, texturePosition, textureVelocity, time: 1.0, delta: 0.0 }; */
    TriShaderMaterial* material = tri_shader_material_new(&tri_shader_birds);
    material->side = TRI_DOUBLE_SIDE;
    birdUniforms = material;
    tri_shader_material_set_color(birdUniforms, "color", tri_color_hex(0xff2200));
    tri_shader_material_set_float(birdUniforms, "time", 1.0f);
    /* delta: 0.0 (the bird shaders do not declare it, so it is not set here) */

    TriMesh* birdMesh = tri_mesh_new(geometry, material);
    birdMesh->rotation.y = TRI_PI / 2;
    birdMesh->matrixAutoUpdate = false;
    tri_object3d_update_matrix(birdMesh);

    tri_object3d_add(scene, birdMesh);
}

/* gui.add( effectController, 'separation', 0.0, 100.0, 1.0 ).onChange( valuesChanger ); ... */
static float clampf(float v, float lo, float hi) { return fminf(hi, fmaxf(lo, v)); }

static void on_event(const TriEvent* e, void* user) {
    (void)user;
    if (e->type == TRI_EVENT_POINTER_MOVE) {
        /* function onPointerMove( event ) */
        mouseX = e->clientX - windowHalfX;
        mouseY = e->clientY - windowHalfY;
        return;
    }
    if (e->type != TRI_EVENT_KEY_DOWN) return;
    switch (e->keyCode) {
    case 'Q': case 'A': effectController.separation = clampf(effectController.separation + (e->keyCode == 'Q' ? 1 : -1), 0, 100); break;
    case 'W': case 'S': effectController.alignment = clampf(effectController.alignment + (e->keyCode == 'W' ? 1 : -1), 0, 100); break;
    case 'E': case 'D': effectController.cohesion = clampf(effectController.cohesion + (e->keyCode == 'E' ? 1 : -1), 0, 100); break;
    default: return;
    }
    valuesChanger();
    printf("separation %.0f alignment %.0f cohesion %.0f\n", effectController.separation, effectController.alignment,
           effectController.cohesion);
}

/* function onWindowResize() */
static void onWindowResize(void* user) {
    (void)user;
    windowHalfX = tri_window_inner_width() / 2.0f;
    windowHalfY = tri_window_inner_height() / 2.0f;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

/* function render() */
static void render(double now) {
    double delta = (now - last) / 1000;

    if (delta > 1) delta = 1; /* safety cap on large deltas */
    last = now;

    tri_shader_material_set_float(positionUniforms, "time", (float)now);
    tri_shader_material_set_float(positionUniforms, "delta", (float)delta);
    tri_shader_material_set_float(velocityUniforms, "time", (float)now);
    tri_shader_material_set_float(velocityUniforms, "delta", (float)delta);
    tri_shader_material_set_float(birdUniforms, "time", (float)now);
    /* birdUniforms.delta: not declared by the bird shaders */

    tri_shader_material_set_vec3(velocityUniforms, "predator",
                                 tri_vec3(0.5f * mouseX / windowHalfX, -0.5f * mouseY / windowHalfY, 0));

    mouseX = 10000;
    mouseY = 10000;

    tri_gpu_computation_renderer_compute(gpuCompute);

    tri_shader_material_set_texture(birdUniforms, "texturePosition",
                                    tri_gpu_computation_renderer_get_current_render_target(gpuCompute, positionVariable)->texture);
    tri_shader_material_set_texture(birdUniforms, "textureVelocity",
                                    tri_gpu_computation_renderer_get_current_render_target(gpuCompute, velocityVariable)->texture);

    tri_renderer_render(renderer, scene, camera);
}

/* function animate() { render(); stats.update(); } */
static void animate(double time, void* user) {
    (void)user;
    render(time);
    tri_stats_update(stats);
}

int main(void) {
    windowHalfX = tri_window_inner_width() / 2.0f;
    windowHalfY = tri_window_inner_height() / 2.0f;

    /* camera = new THREE.PerspectiveCamera( 75, window.innerWidth / window.innerHeight, 1, 3000 );
       camera.position.z = 350; */
    camera = tri_perspective_camera_new(75, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 1, 3000);
    camera->position.z = 350;

    /* scene = new THREE.Scene();
       scene.background = new THREE.Color( 0xffffff );
       scene.fog = new THREE.Fog( 0xffffff, 100, 1000 ); */
    scene = tri_scene_new();
    scene->background = tri_color_hex(0xffffff);
    scene->hasBackground = true;
    scene->fog = tri_fog(0xffffff, 100, 1000);

    /* renderer = new THREE.WebGLRenderer();
       renderer.setPixelRatio( window.devicePixelRatio );
       renderer.setSize( window.innerWidth, window.innerHeight ); */
    renderer = tri_renderer_new(NULL);
    tri_renderer_set_pixel_ratio(renderer, tri_window_device_pixel_ratio());
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());

    initComputeRenderer();

    stats = tri_stats_new();

    tri_window_add_event_listener(on_event, NULL);
    tri_window_add_resize_listener(onWindowResize, NULL);

    valuesChanger();

    initBirds();

    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
