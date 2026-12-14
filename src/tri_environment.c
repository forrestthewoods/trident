/* tri_environment.c -- environment maps, ported from three.js r187 (MIT):
   CubeCamera.update, WebGLCubeRenderTarget.fromEquirectangularTexture, PMREMGenerator and
   WebGLEnvironments (the per-texture cache behind scene.environment and scene.background).
   Everything here draws through the public renderer API with ShaderMaterials. */
#include "tri_internal.h"
#include "shaders/materials/environment.glsl.h"
#include <math.h>

/* -------------------------------------------------------------------------- */
/* CubeCamera                                                                  */
/* -------------------------------------------------------------------------- */

void tri_cube_camera_update(TriCubeCamera* cc, TriRenderer* renderer, void* scene) {
    if (!cc || cc->objectType != TRI_CUBE_CAMERA || !cc->renderTarget || cc->childrenCount < 6) return;
    if (!cc->parent) tri_object3d_update_matrix_world(cc, false);
    TriRenderTarget* rt = cc->renderTarget;
    TriRenderTarget* currentTarget = tri_renderer_get_render_target(renderer);
    int currentFace = tri_renderer_get_active_cube_face(renderer);
    int currentMip = tri_renderer_get_active_mipmap_level(renderer);
    bool mipmapsAutoUpdate = rt->texture->mipmapsAutoUpdate;
    rt->texture->mipmapsAutoUpdate = false;
    for (int face = 0; face < 6; face++) {
        if (face == 5) rt->texture->mipmapsAutoUpdate = mipmapsAutoUpdate; /* mipmaps after the last face */
        tri_renderer_set_render_target_face(renderer, rt, face, cc->activeMipmapLevel);
        tri_renderer_render(renderer, scene, cc->children[face]);
    }
    tri_renderer_set_render_target_face(renderer, currentTarget, currentFace, currentMip);
}

/* -------------------------------------------------------------------------- */
/* PMREMGenerator                                                              */
/* -------------------------------------------------------------------------- */

#define TRI_PMREM_MIN_SIZE 256          /* smaller inputs are upsampled */
#define TRI_PMREM_LOD_MIN 3             /* log2 of the roughest level's face size */
#define TRI_PMREM_GGX_SAMPLES 256
#define TRI_PMREM_INTEGRATION_SIZE 16
#define TRI_PMREM_INTEGRATION_LEVELS 3

struct TriPMREMGenerator {
    TriRenderer*       renderer;
    int                cubeSize;
    TriRenderTarget*   sourceTarget;
    TriCubeCamera*     cubeCamera;
    TriBufferGeometry* boxGeometry;
    TriMesh*           boxMesh;
    TriShaderMaterial* equirectMaterial;
    TriShaderMaterial* ggxMaterial;
    TriShaderMaterial* integrationMaterial;
};

static TriShaderMaterial* tri__pmrem_material(const TriShaderSource* shader) {
    TriShaderMaterial* m = tri_shader_material_new(shader);
    m->side = TRI_BACK_SIDE;
    m->blending = TRI_NO_BLENDING;
    m->depthTest = false;
    m->depthWrite = false;
    return m;
}

TriPMREMGenerator* tri_pmrem_generator_new(TriRenderer* renderer) {
    TriPMREMGenerator* g = (TriPMREMGenerator*)tri__alloc(sizeof(TriPMREMGenerator));
    g->renderer = renderer;
    g->cubeCamera = tri_cube_camera_new(1, 10, NULL);
    g->boxGeometry = tri_box_geometry_new(5, 5, 5, 1, 1, 1);
    g->boxMesh = tri_mesh_new(g->boxGeometry, NULL);
    return g;
}

static int tri__floor_power_of_two(float v) {
    if (v < 1) return 1;
    return 1 << (int)floorf(log2f(v));
}

static void tri__pmrem_set_size(TriPMREMGenerator* g, int cubeSize) {
    int s = tri__floor_power_of_two((float)cubeSize);
    g->cubeSize = s > TRI_PMREM_MIN_SIZE ? s : TRI_PMREM_MIN_SIZE;
}

static TriRenderTarget* tri__pmrem_create_target(int size, bool generateMipmaps, bool depthBuffer, int mipmapCount) {
    TriRenderTargetOptions o = { 0 };
    o.minFilter = TRI_LINEAR_MIPMAP_LINEAR_FILTER;
    o.generateMipmaps = generateMipmaps;
    o.type = TRI_HALF_FLOAT_TYPE;
    o.colorSpace = TRI_NO_COLOR_SPACE; /* LinearSRGBColorSpace */
    o.noDepthBuffer = !depthBuffer;
    o.mipmapCount = mipmapCount;
    return tri_cube_render_target_new(size, &o);
}

static TriRenderTarget* tri__pmrem_allocate_target(TriPMREMGenerator* g) {
    int size = g->cubeSize;
    int maxLod = (int)log2f((float)size) - TRI_PMREM_LOD_MIN;
    TriRenderTarget* t = tri__pmrem_create_target(size, false, false, maxLod + 1);
    snprintf(t->texture->name, sizeof(t->texture->name), "PMREM");
    return t;
}

static TriRenderTarget* tri__pmrem_source_target(TriPMREMGenerator* g) {
    if (!g->sourceTarget || g->sourceTarget->width != g->cubeSize) {
        if (g->sourceTarget) tri_render_target_dispose(g->sourceTarget);
        g->sourceTarget = tri__pmrem_create_target(g->cubeSize, true, false, 0);
    }
    return g->sourceTarget;
}

static void tri__pmrem_render_cube(TriPMREMGenerator* g, TriRenderTarget* target, int lod, TriShaderMaterial* material) {
    g->boxMesh->material = (TriMaterial*)material;
    g->cubeCamera->renderTarget = target;
    g->cubeCamera->activeMipmapLevel = lod;
    /* WebGLRenderer uses the target viewport without scaling it to the active mip */
    int size = target->width >> lod;
    target->viewport.x = 0; target->viewport.y = 0; target->viewport.z = size; target->viewport.w = size;
    tri_cube_camera_update(g->cubeCamera, g->renderer, g->boxMesh);
    target->viewport.z = target->width; target->viewport.w = target->height;
}

static float tri__lod_to_roughness(float lod, float maxLod) {
    return maxLod > 0 ? 1 - sqrtf(1 - lod / maxLod) : 0;
}

static void tri__pmrem_apply(TriPMREMGenerator* g, TriRenderTarget* pmremTarget) {
    if (!g->ggxMaterial) {
        g->ggxMaterial = tri__pmrem_material(&tri_shader_pmrem_ggx);
        g->integrationMaterial = tri__pmrem_material(&tri_shader_pmrem_integration);
    }
    int size = g->cubeSize;
    int maxLod = pmremTarget->mipmapCount - 1;
    tri_shader_material_set_texture(g->ggxMaterial, "envMap", g->sourceTarget->texture);
    tri_shader_material_set_texture(g->integrationMaterial, "envMap", g->sourceTarget->texture);
    tri_shader_material_set_float(g->integrationMaterial, "sourceLod", log2f((float)size / TRI_PMREM_INTEGRATION_SIZE));
    tri_shader_material_set_int(g->integrationMaterial, "sourceSize", TRI_PMREM_INTEGRATION_SIZE);
    for (int lod = 0; lod <= maxLod; lod++) {
        float roughness = tri__lod_to_roughness((float)lod, (float)maxLod);
        if (lod > maxLod - TRI_PMREM_INTEGRATION_LEVELS) {
            tri_shader_material_set_float(g->integrationMaterial, "roughness", roughness);
            tri__pmrem_render_cube(g, pmremTarget, lod, g->integrationMaterial);
        } else {
            /* For V = N, pdf(L) = D(H) / 4. Match the source texel solid angle to
               1 / (GGX_SAMPLES * pdf), with a half-mip bias to reduce sampling noise. */
            float lodBias = roughness > 0 ? log2f((float)size) + 0.5f * log2f(6.0f / (TRI_PMREM_GGX_SAMPLES * powf(roughness, 4))) + 0.5f : 0;
            tri_shader_material_set_float(g->ggxMaterial, "roughness", roughness);
            tri_shader_material_set_float(g->ggxMaterial, "lodBias", lodBias);
            tri__pmrem_render_cube(g, pmremTarget, lod, g->ggxMaterial);
        }
    }
}

TriRenderTarget* tri_pmrem_generator_from_equirectangular(TriPMREMGenerator* g, TriTexture* texture) {
    if (!g || !texture || texture->image.width <= 0) return NULL;
    tri__pmrem_set_size(g, texture->image.width / 4);
    TriRenderTarget* pmremTarget = tri__pmrem_allocate_target(g);
    if (!g->equirectMaterial) g->equirectMaterial = tri__pmrem_material(&tri_shader_pmrem_equirect);
    tri_shader_material_set_texture(g->equirectMaterial, "envMap", texture);
    tri__pmrem_render_cube(g, tri__pmrem_source_target(g), 0, g->equirectMaterial);
    tri__pmrem_apply(g, pmremTarget);
    return pmremTarget;
}

TriRenderTarget* tri_pmrem_generator_from_cubemap(TriPMREMGenerator* g, TriTexture* cubemap) {
    (void)g; (void)cubemap;
    TRI_LOG_WARN("tri_pmrem_generator_from_cubemap: cube textures are not supported yet");
    return NULL;
}

void tri_pmrem_generator_dispose(TriPMREMGenerator* g) {
    if (!g) return;
    if (g->sourceTarget) tri_render_target_dispose(g->sourceTarget);
    if (g->equirectMaterial) tri_material_dispose(g->equirectMaterial);
    if (g->ggxMaterial) tri_material_dispose(g->ggxMaterial);
    if (g->integrationMaterial) tri_material_dispose(g->integrationMaterial);
    tri_object3d_free(g->boxMesh);
    tri_object3d_free(g->cubeCamera);
    tri_buffer_geometry_dispose(g->boxGeometry);
    tri__free(g);
}

/* -------------------------------------------------------------------------- */
/* WebGLEnvironments: the cube / PMREM versions of a texture, made once        */
/* -------------------------------------------------------------------------- */

typedef struct TriEnvCache {
    TriRenderTarget* cube;   /* equirect -> cube map (unblurred backgrounds) */
    TriRenderTarget* pmrem;  /* prefiltered (environment, blurred backgrounds) */
    int              cubeVersion, pmremVersion;
} TriEnvCache;

static TriPMREMGenerator* tri__pmrem_generator;

static TriEnvCache* tri__env_cache(TriTexture* t) {
    if (!t->_env) t->_env = tri__alloc(sizeof(TriEnvCache));
    return (TriEnvCache*)t->_env;
}

/* WebGLCubeRenderTarget.fromEquirectangularTexture */
static TriRenderTarget* tri__cube_from_equirect(TriRenderer* renderer, TriTexture* texture) {
    TriRenderTargetOptions o = { 0 };
    o.type = texture->type;
    o.colorSpace = texture->colorSpace;
    o.generateMipmaps = texture->generateMipmaps;
    o.minFilter = texture->minFilter;
    o.magFilter = texture->magFilter;
    TriRenderTarget* rt = tri_cube_render_target_new(texture->image.height, &o);

    TriBufferGeometry* geometry = tri_box_geometry_new(5, 5, 5, 1, 1, 1);
    TriShaderMaterial* material = tri_shader_material_new(&tri_shader_cube_from_equirect);
    material->side = TRI_BACK_SIDE;
    material->blending = TRI_NO_BLENDING;
    tri_shader_material_set_texture(material, "tEquirect", texture);
    TriMesh* mesh = tri_mesh_new(geometry, material);
    TriTextureFilter currentMinFilter = texture->minFilter;
    /* avoid blurred poles */
    if (texture->minFilter == TRI_LINEAR_MIPMAP_LINEAR_FILTER) texture->minFilter = TRI_LINEAR_FILTER;
    TriCubeCamera* camera = tri_cube_camera_new(1, 10, rt);
    tri_cube_camera_update(camera, renderer, mesh);
    texture->minFilter = currentMinFilter;
    tri_object3d_free(camera);
    tri_object3d_free(mesh);
    tri_material_dispose(material);
    tri_buffer_geometry_dispose(geometry);
    return rt;
}

static bool tri__is_equirect(const TriTexture* t) {
    return t && t->mapping == TRI_EQUIRECTANGULAR_REFLECTION_MAPPING && t->image.width > 0 && t->image.height > 0;
}

TriRenderTarget* tri__environment_cube(TriRenderer* renderer, TriTexture* t) {
    if (!tri__is_equirect(t)) return NULL;
    TriEnvCache* c = tri__env_cache(t);
    if (c->cube && c->cubeVersion == t->version) return c->cube;
    if (c->cube) tri_render_target_dispose(c->cube);
    c->cube = tri__cube_from_equirect(renderer, t);
    c->cubeVersion = t->version;
    return c->cube;
}

TriRenderTarget* tri__environment_pmrem(TriRenderer* renderer, TriTexture* t) {
    if (!tri__is_equirect(t)) return NULL;
    TriEnvCache* c = tri__env_cache(t);
    if (c->pmrem && c->pmremVersion == t->version) return c->pmrem;
    if (c->pmrem) tri_render_target_dispose(c->pmrem);
    if (!tri__pmrem_generator) tri__pmrem_generator = tri_pmrem_generator_new(renderer);
    c->pmrem = tri_pmrem_generator_from_equirectangular(tri__pmrem_generator, t);
    c->pmremVersion = t->version;
    return c->pmrem;
}

void tri__environment_release(TriTexture* t) {
    TriEnvCache* c = (TriEnvCache*)t->_env;
    if (!c) return;
    if (c->cube) tri_render_target_dispose(c->cube);
    if (c->pmrem) tri_render_target_dispose(c->pmrem);
    tri__free(c);
    t->_env = NULL;
}
