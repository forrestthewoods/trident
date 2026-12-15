/* tri_gpu_computation.c -- GPUComputationRenderer, ported from three.js
   examples/jsm/misc/GPUComputationRenderer.js (MIT License, Copyright 2010-2026 three.js authors).
   The pass-through shader is in src/shaders/materials/gpu_computation.glsl. */
#include "tri_internal.h"
#include "shaders/materials/gpu_computation.glsl.h"
#include <stdio.h>
#include <string.h>

static bool tri__shader_has_uniform(const TriShaderMaterial* m, const char* name) {
    for (int i = 0; i < m->shader->uniformCount; i++)
        if (strcmp(m->shader->uniforms[i].name, name) == 0) return true;
    return false;
}

TriGPUComputationRenderer* tri_gpu_computation_renderer_new(int sizeX, int sizeY, TriRenderer* renderer) {
    TriGPUComputationRenderer* gpu = (TriGPUComputationRenderer*)tri__alloc(sizeof(TriGPUComputationRenderer));
    gpu->sizeX = sizeX;
    gpu->sizeY = sizeY;
    gpu->_renderer = renderer;
    gpu->_dataType = TRI_FLOAT_TYPE;
    gpu->_passThruShader = tri_gpu_computation_renderer_create_shader_material(gpu, &tri_shader_gpucomputation_passthru);
    gpu->_quad = tri_full_screen_quad_new(gpu->_passThruShader);
    return gpu;
}

void tri_gpu_computation_renderer_set_data_type(TriGPUComputationRenderer* gpu, TriTextureDataType type) {
    gpu->_dataType = type;
}

TriGPUComputationVariable* tri_gpu_computation_renderer_add_variable(TriGPUComputationRenderer* gpu, const char* variableName,
                                                                     const TriShaderSource* computeFragmentShader,
                                                                     TriTexture* initialValueTexture) {
    TriGPUComputationVariable* v = (TriGPUComputationVariable*)tri__alloc(sizeof(TriGPUComputationVariable));
    snprintf(v->name, sizeof(v->name), "%s", variableName);
    v->initialValueTexture = initialValueTexture;
    v->material = tri_gpu_computation_renderer_create_shader_material(gpu, computeFragmentShader);
    v->dependencyCount = -1;
    v->minFilter = TRI_NEAREST_FILTER;
    v->magFilter = TRI_NEAREST_FILTER;
    TriGPUComputationVariable** list = (TriGPUComputationVariable**)tri__alloc(sizeof(*list) * (size_t)(gpu->variableCount + 1));
    if (gpu->variableCount) memcpy(list, gpu->variables, sizeof(*list) * (size_t)gpu->variableCount);
    tri__free(gpu->variables);
    gpu->variables = list;
    gpu->variables[gpu->variableCount++] = v;
    return v;
}

void tri_gpu_computation_renderer_set_variable_dependencies(TriGPUComputationRenderer* gpu, TriGPUComputationVariable* variable,
                                                            TriGPUComputationVariable** dependencies, int count) {
    (void)gpu;
    if (!dependencies) { variable->dependencyCount = -1; return; }
    if (count > TRI_GPU_COMPUTATION_MAX_DEPENDENCIES) {
        TRI_LOG_WARN("GPUComputationRenderer: at most %d dependencies per variable", TRI_GPU_COMPUTATION_MAX_DEPENDENCIES);
        count = TRI_GPU_COMPUTATION_MAX_DEPENDENCIES;
    }
    for (int i = 0; i < count; i++) variable->dependencies[i] = dependencies[i];
    variable->dependencyCount = count;
}

static void tri__gpu_computation_fill_targets(void* user) {
    TriGPUComputationRenderer* gpu = (TriGPUComputationRenderer*)user;
    for (int i = 0; i < gpu->variableCount; i++) {
        TriGPUComputationVariable* variable = gpu->variables[i];
        tri_gpu_computation_renderer_render_texture(gpu, variable->initialValueTexture, variable->renderTargets[0]);
        tri_gpu_computation_renderer_render_texture(gpu, variable->initialValueTexture, variable->renderTargets[1]);
    }
}

const char* tri_gpu_computation_renderer_init(TriGPUComputationRenderer* gpu) {
    static char error[256];
    for (int i = 0; i < gpu->variableCount; i++) {
        TriGPUComputationVariable* variable = gpu->variables[i];

        /* Creates rendertargets and initialize them with input texture */
        variable->renderTargets[0] = tri_gpu_computation_renderer_create_render_target(gpu, gpu->sizeX, gpu->sizeY,
            variable->wrapS, variable->wrapT, variable->minFilter, variable->magFilter);
        variable->renderTargets[1] = tri_gpu_computation_renderer_create_render_target(gpu, gpu->sizeX, gpu->sizeY,
            variable->wrapS, variable->wrapT, variable->minFilter, variable->magFilter);

        /* three.js adds a sampler uniform per dependency here; trident shaders declare them.
           Check that the dependencies exist. */
        for (int d = 0; d < variable->dependencyCount; d++) {
            TriGPUComputationVariable* depVar = variable->dependencies[d];
            if (strcmp(depVar->name, variable->name) == 0) continue;
            bool found = false;
            for (int j = 0; j < gpu->variableCount; j++)
                if (strcmp(depVar->name, gpu->variables[j]->name) == 0) { found = true; break; }
            if (!found) {
                snprintf(error, sizeof(error), "Variable dependency not found. Variable=%s, dependency=%s",
                         variable->name, depVar->name);
                return error;
            }
        }
    }
    /* initialize the render targets with the input textures (at the start of the first
       frame if the animation loop hasn't started yet) */
    if (!tri__renderer_defer(gpu->_renderer, tri__gpu_computation_fill_targets, gpu)) tri__gpu_computation_fill_targets(gpu);
    gpu->currentTextureIndex = 0;
    return NULL;
}

void tri_gpu_computation_renderer_compute(TriGPUComputationRenderer* gpu) {
    int currentTextureIndex = gpu->currentTextureIndex;
    int nextTextureIndex = gpu->currentTextureIndex == 0 ? 1 : 0;
    for (int i = 0; i < gpu->variableCount; i++) {
        TriGPUComputationVariable* variable = gpu->variables[i];
        /* Sets texture dependencies uniforms */
        for (int d = 0; d < variable->dependencyCount; d++) {
            TriGPUComputationVariable* depVar = variable->dependencies[d];
            tri_shader_material_set_texture(variable->material, depVar->name, depVar->renderTargets[currentTextureIndex]->texture);
        }
        /* Performs the computation for this variable */
        tri_gpu_computation_renderer_do_render_target(gpu, variable->material, variable->renderTargets[nextTextureIndex]);
    }
    gpu->currentTextureIndex = nextTextureIndex;
}

TriRenderTarget* tri_gpu_computation_renderer_get_current_render_target(const TriGPUComputationRenderer* gpu,
                                                                        const TriGPUComputationVariable* variable) {
    return variable->renderTargets[gpu->currentTextureIndex];
}

TriRenderTarget* tri_gpu_computation_renderer_get_alternate_render_target(const TriGPUComputationRenderer* gpu,
                                                                          const TriGPUComputationVariable* variable) {
    return variable->renderTargets[gpu->currentTextureIndex == 0 ? 1 : 0];
}

void tri_gpu_computation_renderer_dispose(TriGPUComputationRenderer* gpu) {
    if (!gpu) return;
    tri__renderer_cancel_deferred(gpu->_renderer, gpu);
    tri_full_screen_quad_dispose(gpu->_quad);
    tri_material_dispose(gpu->_passThruShader);
    for (int i = 0; i < gpu->variableCount; i++) {
        TriGPUComputationVariable* variable = gpu->variables[i];
        if (variable->initialValueTexture) tri_texture_dispose(variable->initialValueTexture);
        for (int j = 0; j < 2; j++)
            if (variable->renderTargets[j]) tri_render_target_dispose(variable->renderTargets[j]);
        tri_material_dispose(variable->material);
        tri__free(variable);
    }
    tri__free(gpu->variables);
    tri__free(gpu);
}

void tri_gpu_computation_renderer_add_resolution_define(TriGPUComputationRenderer* gpu, TriShaderMaterial* material) {
    /* three.js: material.defines.resolution = 'vec2( sizeX, sizeY )'. Shaders compiled ahead of
       time take it as a uniform instead (or #define it themselves). */
    if (tri__shader_has_uniform(material, "resolution"))
        tri_shader_material_set_vec2(material, "resolution", (TriVector2){ (float)gpu->sizeX, (float)gpu->sizeY });
}

TriShaderMaterial* tri_gpu_computation_renderer_create_shader_material(TriGPUComputationRenderer* gpu,
                                                                       const TriShaderSource* computeFragmentShader) {
    TriShaderMaterial* material = tri_shader_material_new(computeFragmentShader);
    snprintf(material->name, sizeof(material->name), "GPUComputationShader");
    tri_gpu_computation_renderer_add_resolution_define(gpu, material);
    return material;
}

TriRenderTarget* tri_gpu_computation_renderer_create_render_target(TriGPUComputationRenderer* gpu, int sizeXTexture, int sizeYTexture,
                                                                   TriWrapping wrapS, TriWrapping wrapT,
                                                                   TriTextureFilter minFilter, TriTextureFilter magFilter) {
    TriRenderTargetOptions o = { 0 };
    o.wrapS = wrapS ? wrapS : TRI_CLAMP_TO_EDGE_WRAPPING;
    o.wrapT = wrapT ? wrapT : TRI_CLAMP_TO_EDGE_WRAPPING;
    o.minFilter = minFilter ? minFilter : TRI_NEAREST_FILTER;
    o.magFilter = magFilter ? magFilter : TRI_NEAREST_FILTER;
    o.format = TRI_RGBA_FORMAT;
    o.type = gpu->_dataType;
    o.noDepthBuffer = true;
    return tri_render_target_new(sizeXTexture ? sizeXTexture : gpu->sizeX, sizeYTexture ? sizeYTexture : gpu->sizeY, &o);
}

TriTexture* tri_gpu_computation_renderer_create_texture(TriGPUComputationRenderer* gpu) {
    TriTexture* texture = tri_data_texture_new(NULL, gpu->sizeX, gpu->sizeY, TRI_RGBA_FORMAT, TRI_FLOAT_TYPE);
    texture->needsUpdate = true;
    return texture;
}

void tri_gpu_computation_renderer_render_texture(TriGPUComputationRenderer* gpu, TriTexture* input, TriRenderTarget* output) {
    tri_shader_material_set_texture(gpu->_passThruShader, "passThruTexture", input);
    tri_gpu_computation_renderer_do_render_target(gpu, gpu->_passThruShader, output);
    tri_shader_material_set_texture(gpu->_passThruShader, "passThruTexture", NULL);
}

void tri_gpu_computation_renderer_do_render_target(TriGPUComputationRenderer* gpu, TriShaderMaterial* material, TriRenderTarget* output) {
    TriRenderer* renderer = gpu->_renderer;
    TriRenderTarget* currentRenderTarget = tri_renderer_get_render_target(renderer);
    bool currentShadowAutoUpdate = renderer->shadowMap.autoUpdate;
    renderer->shadowMap.autoUpdate = false; /* Avoid re-computing shadows */
    gpu->_quad->mesh->material = (TriMaterial*)material;
    tri_renderer_set_render_target(renderer, output);
    tri_full_screen_quad_render(gpu->_quad, renderer);
    gpu->_quad->mesh->material = (TriMaterial*)gpu->_passThruShader;
    renderer->shadowMap.autoUpdate = currentShadowAutoUpdate;
    tri_renderer_set_render_target(renderer, currentRenderTarget);
}
