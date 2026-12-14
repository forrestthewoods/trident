/* tri_renderer.c -- the renderer (three.js WebGLRenderer equivalent).
   sokol_gfx is an implementation detail and never appears in the public API. */
#include "tri_internal.h"
#include "tri_sokol_config.h"
#include "sokol_gfx.h"
#include "sokol_app.h"
#include "sokol_glue.h"
#include "shaders/tri_shaders.glsl.h"

enum { TRI_PROG_BASIC, TRI_PROG_LAMBERT, TRI_PROG_PHONG, TRI_PROG_NORMAL, TRI_PROG_COUNT };

#define TRI_MAX_PIPELINES 128
#define TRI_MAX_DIR_LIGHTS 4
#define TRI_MAX_POINT_LIGHTS 4

typedef struct TriRenderItem {
    TriMesh*     mesh;
    TriMaterial* material;
    int          program;
    float        z;
    int          renderOrder;
    int          order; /* insertion order, keeps sorting stable */
} TriRenderItem;

typedef struct TriLightState {
    float ambient[3];
    int   dirCount, pointCount;
    float dirDirection[TRI_MAX_DIR_LIGHTS][4];
    float dirColor[TRI_MAX_DIR_LIGHTS][4];
    float pointPosition[TRI_MAX_POINT_LIGHTS][4];
    float pointColor[TRI_MAX_POINT_LIGHTS][4];
    float pointParams[TRI_MAX_POINT_LIGHTS][4];
} TriLightState;

struct TriRenderer {
    TriRendererParameters params;
    int      width, height;
    float    pixelRatio;
    TriColor clearColor; /* linear */
    float    clearAlpha;
    char     title[128];

    TriAnimationCallback loop;
    void*                loopUser;

    bool        gfxReady;
    sg_shader   shaders[TRI_PROG_COUNT];
    struct { uint32_t key; sg_pipeline pipeline; } pipelines[TRI_MAX_PIPELINES];
    int         pipelineCount;
    sg_buffer   zeroBuffer;
    size_t      zeroBufferSize;
    bool        passOpen;

    TriRenderItem* opaque;
    int            opaqueCount, opaqueCap;
    TriRenderItem* transparent;
    int            transparentCount, transparentCap;
    TriLightState  lights;
    int            itemOrder;

    TriRenderInfo info;
};

static TriRenderer* tri__renderer; /* only one renderer is supported */

/* -------------------------------------------------------------------------- */
/* Creation and settings                                                       */
/* -------------------------------------------------------------------------- */

TriRenderer* tri_renderer_new(const TriRendererParameters* params) {
    if (tri__renderer) {
        TRI_LOG_ERROR("tri_renderer_new: only one renderer is supported");
        return tri__renderer;
    }
    TriRenderer* r = (TriRenderer*)tri__alloc(sizeof(TriRenderer));
    if (params) r->params = *params;
    r->width = 1280;
    r->height = 720;
    r->pixelRatio = 1;
    r->clearColor = tri_color_rgb(0, 0, 0);
    r->clearAlpha = 1; /* opaque canvas */
    snprintf(r->title, sizeof(r->title), "trident");
    tri__renderer = r;
    return r;
}

void tri_renderer_set_size(TriRenderer* r, int width, int height) {
    if (tri__app_running()) return; /* the window/canvas owns its size once running */
    r->width = width;
    r->height = height;
}

void tri_renderer_get_size(TriRenderer* r, int* width, int* height) {
    if (tri__app_running()) {
        if (width) *width = tri_window_inner_width();
        if (height) *height = tri_window_inner_height();
    } else {
        if (width) *width = r->width;
        if (height) *height = r->height;
    }
}

void tri_renderer_set_pixel_ratio(TriRenderer* r, float ratio) { r->pixelRatio = ratio; }
float tri_renderer_get_pixel_ratio(TriRenderer* r) { return tri__app_running() ? sapp_dpi_scale() : r->pixelRatio; }

void tri_renderer_set_clear_color(TriRenderer* r, uint32_t hex, float alpha) {
    r->clearColor = tri_color_hex(hex);
    r->clearAlpha = alpha;
}

void tri_renderer_set_title(TriRenderer* r, const char* title) {
    snprintf(r->title, sizeof(r->title), "%s", title ? title : "");
}

TriRenderInfo tri_renderer_info(TriRenderer* r) { return r->info; }

/* -------------------------------------------------------------------------- */
/* GPU resources                                                               */
/* -------------------------------------------------------------------------- */

static void tri__gfx_init(void) {
    TriRenderer* r = tri__renderer;
    sg_backend backend = sg_query_backend();
    r->shaders[TRI_PROG_BASIC] = sg_make_shader(basic_shader_desc(backend));
    r->shaders[TRI_PROG_LAMBERT] = sg_make_shader(lambert_shader_desc(backend));
    r->shaders[TRI_PROG_PHONG] = sg_make_shader(phong_shader_desc(backend));
    r->shaders[TRI_PROG_NORMAL] = sg_make_shader(normal_shader_desc(backend));
    r->gfxReady = true;
}

void tri__renderer_release_attribute(TriBufferAttribute* attr) {
    if (attr && attr->_gpuBuffer && tri__renderer && tri__renderer->gfxReady) {
        sg_destroy_buffer((sg_buffer){ attr->_gpuBuffer });
    }
    if (attr) attr->_gpuBuffer = 0;
}

static size_t tri__attr_bytes(const TriBufferAttribute* a) {
    size_t elem = a->arrayType == TRI_UINT16 ? 2 : 4;
    return elem * (size_t)a->count * (size_t)a->itemSize;
}

/* Creates or refreshes the GPU copy of an attribute. Buffers are immutable;
   an update re-creates the buffer (fine for now, streaming comes later). */
static sg_buffer tri__upload_attribute(TriBufferAttribute* a, bool isIndex) {
    if (a->needsUpdate) {
        a->version++;
        a->needsUpdate = false;
    }
    if (a->_gpuBuffer && a->_gpuVersion == a->version) return (sg_buffer){ a->_gpuBuffer };
    if (a->_gpuBuffer) sg_destroy_buffer((sg_buffer){ a->_gpuBuffer });
    size_t bytes = tri__attr_bytes(a);
    sg_buffer_desc desc = { 0 };
    desc.usage.vertex_buffer = !isIndex;
    desc.usage.index_buffer = isIndex;
    desc.data.ptr = a->array;
    desc.data.size = bytes;
    desc.label = isIndex ? "trident-index" : "trident-attribute";
    sg_buffer buf = sg_make_buffer(&desc);
    a->_gpuBuffer = buf.id;
    a->_gpuVersion = a->version;
    a->_gpuSize = bytes;
    return buf;
}

/* A buffer of zeros, bound in place of missing vertex attributes. */
static sg_buffer tri__zero_buffer(TriRenderer* r, size_t bytes) {
    if (r->zeroBuffer.id && r->zeroBufferSize >= bytes) return r->zeroBuffer;
    if (r->zeroBuffer.id) sg_destroy_buffer(r->zeroBuffer);
    size_t size = 4096;
    while (size < bytes) size *= 2;
    void* zeros = tri__alloc(size);
    r->zeroBuffer = sg_make_buffer(&(sg_buffer_desc){ .data = { zeros, size }, .label = "trident-zeros" });
    r->zeroBufferSize = size;
    tri__free(zeros);
    return r->zeroBuffer;
}

static int tri__program_for(const TriMaterial* m) {
    switch (m->materialType) {
    case TRI_MESH_LAMBERT_MATERIAL: return TRI_PROG_LAMBERT;
    case TRI_MESH_PHONG_MATERIAL: return TRI_PROG_PHONG;
    case TRI_MESH_NORMAL_MATERIAL: return TRI_PROG_NORMAL;
    case TRI_MESH_BASIC_MATERIAL:
    default: return TRI_PROG_BASIC;
    }
}

static sg_pipeline tri__get_pipeline(TriRenderer* r, int program, const TriMaterial* m, sg_index_type indexType) {
    uint32_t key = (uint32_t)program | ((uint32_t)m->side << 4) | ((uint32_t)(m->transparent ? 1 : 0) << 6) |
                   ((uint32_t)(m->depthTest ? 1 : 0) << 7) | ((uint32_t)(m->depthWrite ? 1 : 0) << 8) |
                   ((uint32_t)indexType << 9);
    for (int i = 0; i < r->pipelineCount; i++)
        if (r->pipelines[i].key == key) return r->pipelines[i].pipeline;

    sg_pipeline_desc desc = { 0 };
    desc.shader = r->shaders[program];
    desc.layout.buffers[0].stride = 12;
    desc.layout.buffers[1].stride = 12;
    desc.layout.buffers[2].stride = 8;
    desc.layout.attrs[0] = (sg_vertex_attr_state){ .buffer_index = 0, .format = SG_VERTEXFORMAT_FLOAT3 };
    desc.layout.attrs[1] = (sg_vertex_attr_state){ .buffer_index = 1, .format = SG_VERTEXFORMAT_FLOAT3 };
    desc.layout.attrs[2] = (sg_vertex_attr_state){ .buffer_index = 2, .format = SG_VERTEXFORMAT_FLOAT2 };
    desc.index_type = indexType;
    desc.face_winding = SG_FACEWINDING_CCW; /* three.js convention */
    desc.cull_mode = m->side == TRI_FRONT_SIDE ? SG_CULLMODE_BACK : (m->side == TRI_BACK_SIDE ? SG_CULLMODE_FRONT : SG_CULLMODE_NONE);
    desc.depth.compare = m->depthTest ? SG_COMPAREFUNC_LESS_EQUAL : SG_COMPAREFUNC_ALWAYS;
    desc.depth.write_enabled = m->depthWrite;
    if (m->transparent) {
        /* three.js NormalBlending without premultiplied alpha */
        desc.colors[0].blend = (sg_blend_state){
            .enabled = true,
            .src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA,
            .dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .src_factor_alpha = SG_BLENDFACTOR_ONE,
            .dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        };
    }
    desc.label = "trident-pipeline";
    sg_pipeline pip = sg_make_pipeline(&desc);
    if (r->pipelineCount < TRI_MAX_PIPELINES) {
        r->pipelines[r->pipelineCount].key = key;
        r->pipelines[r->pipelineCount].pipeline = pip;
        r->pipelineCount++;
    } else {
        TRI_LOG_ERROR("pipeline cache is full");
    }
    return pip;
}

/* -------------------------------------------------------------------------- */
/* Scene traversal                                                             */
/* -------------------------------------------------------------------------- */

static void tri__push_item(TriRenderItem** arr, int* count, int* cap, TriRenderItem item) {
    if (*count == *cap) {
        *cap = *cap ? *cap * 2 : 64;
        *arr = (TriRenderItem*)realloc(*arr, sizeof(TriRenderItem) * (size_t)*cap);
        if (!*arr) abort();
    }
    (*arr)[(*count)++] = item;
}

static void tri__project_object(TriRenderer* r, TriObject3D* o, const TriCamera* camera, const TriMatrix4* viewProj) {
    if (!o->visible) return;
    switch (o->objectType) {
    case TRI_MESH: {
        TriMesh* mesh = (TriMesh*)o;
        if (mesh->geometry && mesh->material && mesh->material->visible) {
            TriVector3 p = tri_vec3_set_from_matrix_position(&o->matrixWorld);
            p = tri_vec3_apply_matrix4(p, viewProj);
            TriRenderItem item = { mesh, mesh->material, tri__program_for(mesh->material), p.z, o->renderOrder, r->itemOrder++ };
            if (mesh->material->transparent) tri__push_item(&r->transparent, &r->transparentCount, &r->transparentCap, item);
            else tri__push_item(&r->opaque, &r->opaqueCount, &r->opaqueCap, item);
        }
        break;
    }
    case TRI_AMBIENT_LIGHT: {
        TriLight* l = (TriLight*)o;
        r->lights.ambient[0] += l->color.r * l->intensity;
        r->lights.ambient[1] += l->color.g * l->intensity;
        r->lights.ambient[2] += l->color.b * l->intensity;
        break;
    }
    case TRI_DIRECTIONAL_LIGHT: {
        TriDirectionalLight* l = (TriDirectionalLight*)o;
        if (r->lights.dirCount >= TRI_MAX_DIR_LIGHTS) { TRI_LOG_WARN("too many directional lights (max %d)", TRI_MAX_DIR_LIGHTS); break; }
        if (l->target && !l->target->parent) tri_object3d_update_matrix_world(l->target, false);
        TriVector3 from = tri_vec3_set_from_matrix_position(&o->matrixWorld);
        TriVector3 to = l->target ? tri_vec3_set_from_matrix_position(&l->target->matrixWorld) : tri_vec3(0, 0, 0);
        TriVector3 dir = tri_vec3_transform_direction(tri_vec3_sub(from, to), &camera->matrixWorldInverse);
        int i = r->lights.dirCount++;
        r->lights.dirDirection[i][0] = dir.x; r->lights.dirDirection[i][1] = dir.y; r->lights.dirDirection[i][2] = dir.z;
        r->lights.dirColor[i][0] = l->color.r * l->intensity;
        r->lights.dirColor[i][1] = l->color.g * l->intensity;
        r->lights.dirColor[i][2] = l->color.b * l->intensity;
        break;
    }
    case TRI_POINT_LIGHT: {
        TriPointLight* l = (TriPointLight*)o;
        if (r->lights.pointCount >= TRI_MAX_POINT_LIGHTS) { TRI_LOG_WARN("too many point lights (max %d)", TRI_MAX_POINT_LIGHTS); break; }
        TriVector3 p = tri_vec3_apply_matrix4(tri_vec3_set_from_matrix_position(&o->matrixWorld), &camera->matrixWorldInverse);
        int i = r->lights.pointCount++;
        r->lights.pointPosition[i][0] = p.x; r->lights.pointPosition[i][1] = p.y; r->lights.pointPosition[i][2] = p.z;
        r->lights.pointColor[i][0] = l->color.r * l->intensity;
        r->lights.pointColor[i][1] = l->color.g * l->intensity;
        r->lights.pointColor[i][2] = l->color.b * l->intensity;
        r->lights.pointParams[i][0] = l->distance;
        r->lights.pointParams[i][1] = l->decay;
        break;
    }
    default: break;
    }
    for (int i = 0; i < o->childrenCount; i++) tri__project_object(r, o->children[i], camera, viewProj);
}

/* three.js painterSortStable / reversePainterSortStable (minus program/material id keys
   that only matter for state-change batching). */
static int tri__cmp_opaque(const void* pa, const void* pb) {
    const TriRenderItem* a = (const TriRenderItem*)pa;
    const TriRenderItem* b = (const TriRenderItem*)pb;
    if (a->renderOrder != b->renderOrder) return a->renderOrder - b->renderOrder;
    if (a->program != b->program) return a->program - b->program;
    if (a->z != b->z) return a->z < b->z ? -1 : 1;
    return a->order - b->order;
}

static int tri__cmp_transparent(const void* pa, const void* pb) {
    const TriRenderItem* a = (const TriRenderItem*)pa;
    const TriRenderItem* b = (const TriRenderItem*)pb;
    if (a->renderOrder != b->renderOrder) return a->renderOrder - b->renderOrder;
    if (a->z != b->z) return a->z > b->z ? -1 : 1;
    return a->order - b->order;
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                     */
/* -------------------------------------------------------------------------- */

static void tri__copy_mat4(float* dst, const TriMatrix4* m) { memcpy(dst, m->elements, sizeof(float) * 16); }

static void tri__draw_item(TriRenderer* r, const TriRenderItem* item, const TriCamera* camera) {
    TriMesh* mesh = item->mesh;
    TriBufferGeometry* g = mesh->geometry;
    TriMaterial* m = item->material;

    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(g, "position");
    if (!pos || pos->arrayType != TRI_FLOAT32 || pos->itemSize != 3) {
        TRI_LOG_WARN("mesh %u: geometry needs a 3-component float 'position' attribute", mesh->id);
        return;
    }
    TriBufferAttribute* nrm = tri_buffer_geometry_get_attribute(g, "normal");
    TriBufferAttribute* uv = tri_buffer_geometry_get_attribute(g, "uv");
    if (nrm && (nrm->arrayType != TRI_FLOAT32 || nrm->itemSize != 3 || nrm->count < pos->count)) nrm = NULL;
    if (uv && (uv->arrayType != TRI_FLOAT32 || uv->itemSize != 2 || uv->count < pos->count)) uv = NULL;

    sg_bindings bind = { 0 };
    bind.vertex_buffers[0] = tri__upload_attribute(pos, false);
    bind.vertex_buffers[1] = nrm ? tri__upload_attribute(nrm, false) : tri__zero_buffer(r, (size_t)pos->count * 12);
    bind.vertex_buffers[2] = uv ? tri__upload_attribute(uv, false) : tri__zero_buffer(r, (size_t)pos->count * 8);

    sg_index_type indexType = SG_INDEXTYPE_NONE;
    int count = pos->count;
    if (g->index) {
        bind.index_buffer = tri__upload_attribute(g->index, true);
        indexType = g->index->arrayType == TRI_UINT16 ? SG_INDEXTYPE_UINT16 : SG_INDEXTYPE_UINT32;
        count = g->index->count;
    }
    int start = g->drawRange.start;
    if (g->drawRange.count >= 0 && start + g->drawRange.count < count) count = start + g->drawRange.count;
    count -= start;
    if (count <= 0) return;

    sg_apply_pipeline(tri__get_pipeline(r, item->program, m, indexType));
    sg_apply_bindings(&bind);

    vs_params_t vs;
    TriMatrix4 modelView = tri_mat4_multiply(&camera->matrixWorldInverse, &mesh->matrixWorld);
    TriMatrix3 n3 = tri_mat3_get_normal_matrix(&modelView);
    TriMatrix4 n4 = tri_mat4_identity();
    for (int c = 0; c < 3; c++)
        for (int row = 0; row < 3; row++) n4.elements[c * 4 + row] = n3.elements[c * 3 + row];
    tri__copy_mat4(vs.modelMatrix, &mesh->matrixWorld);
    tri__copy_mat4(vs.modelViewMatrix, &modelView);
    tri__copy_mat4(vs.projectionMatrix, &camera->projectionMatrix);
    tri__copy_mat4(vs.normalMatrix, &n4);
    sg_apply_uniforms(UB_vs_params, &SG_RANGE(vs));

    fs_params_t fs;
    memset(&fs, 0, sizeof(fs));
    TriColor color = tri_color_rgb(1, 1, 1), emissive = tri_color_rgb(0, 0, 0);
    bool flat = false;
    switch (m->materialType) {
    case TRI_MESH_BASIC_MATERIAL: color = ((TriMeshBasicMaterial*)m)->color; break;
    case TRI_MESH_LAMBERT_MATERIAL: {
        TriMeshLambertMaterial* lm = (TriMeshLambertMaterial*)m;
        color = lm->color;
        emissive = tri_color_multiply_scalar(lm->emissive, lm->emissiveIntensity);
        break;
    }
    case TRI_MESH_PHONG_MATERIAL: {
        TriMeshPhongMaterial* pm = (TriMeshPhongMaterial*)m;
        color = pm->color;
        emissive = tri_color_multiply_scalar(pm->emissive, pm->emissiveIntensity);
        fs.specular[0] = pm->specular.r;
        fs.specular[1] = pm->specular.g;
        fs.specular[2] = pm->specular.b;
        fs.specular[3] = fmaxf(pm->shininess, 1e-4f); /* three.js clamps the same way */
        break;
    }
    case TRI_MESH_NORMAL_MATERIAL: flat = ((TriMeshNormalMaterial*)m)->flatShading; break;
    default: break;
    }
    fs.diffuse[0] = color.r;
    fs.diffuse[1] = color.g;
    fs.diffuse[2] = color.b;
    fs.diffuse[3] = m->transparent ? m->opacity : 1.0f; /* three.js opaque_fragment */
    fs.emissive[0] = emissive.r;
    fs.emissive[1] = emissive.g;
    fs.emissive[2] = emissive.b;
    memcpy(fs.ambientLightColor, r->lights.ambient, sizeof(float) * 3);
    memcpy(fs.dirLightDirection, r->lights.dirDirection, sizeof(fs.dirLightDirection));
    memcpy(fs.dirLightColor, r->lights.dirColor, sizeof(fs.dirLightColor));
    memcpy(fs.pointLightPosition, r->lights.pointPosition, sizeof(fs.pointLightPosition));
    memcpy(fs.pointLightColor, r->lights.pointColor, sizeof(fs.pointLightColor));
    memcpy(fs.pointLightParams, r->lights.pointParams, sizeof(fs.pointLightParams));
    fs.params[0] = (float)r->lights.dirCount;
    fs.params[1] = (float)r->lights.pointCount;
    fs.params[2] = (float)m->side;
    fs.params[3] = flat ? 1.0f : 0.0f;
    sg_apply_uniforms(UB_fs_params, &SG_RANGE(fs));

    sg_draw(start, count, 1);
    r->info.calls++;
    r->info.triangles += count / 3;
}

void tri_renderer_render(TriRenderer* r, void* sceneArg, void* cameraArg) {
    TriObject3D* scene = tri__as_object3d(sceneArg, "tri_renderer_render");
    TriObject3D* camObj = tri__as_object3d(cameraArg, "tri_renderer_render");
    if (!scene || !camObj) return;
    if (!tri__is_camera(camObj)) {
        TRI_LOG_ERROR("tri_renderer_render: camera argument is not a camera");
        return;
    }
    if (!r->gfxReady) {
        TRI_LOG_ERROR("tri_renderer_render: call this from the animation loop (tri_renderer_set_animation_loop)");
        return;
    }
    TriCamera* camera = (TriCamera*)camObj;

    /* update scene graph */
    if (scene->matrixWorldAutoUpdate) tri_object3d_update_matrix_world(scene, false);
    if (!camera->parent && camera->matrixWorldAutoUpdate) tri_object3d_update_matrix_world(camera, false);

    /* collect */
    r->opaqueCount = 0;
    r->transparentCount = 0;
    r->itemOrder = 0;
    memset(&r->lights, 0, sizeof(r->lights));
    TriMatrix4 viewProj = tri_mat4_multiply(&camera->projectionMatrix, &camera->matrixWorldInverse);
    tri__project_object(r, scene, camera, &viewProj);
    qsort(r->opaque, (size_t)r->opaqueCount, sizeof(TriRenderItem), tri__cmp_opaque);
    qsort(r->transparent, (size_t)r->transparentCount, sizeof(TriRenderItem), tri__cmp_transparent);

    /* begin the swapchain pass on the first render of the frame */
    if (!r->passOpen) {
        TriColor c = r->clearColor;
        float a = r->clearAlpha;
        if (scene->objectType == TRI_SCENE && ((TriScene*)scene)->hasBackground) {
            c = ((TriScene*)scene)->background;
            a = 1;
        }
        sg_pass pass = { 0 };
        pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
        /* the canvas is sRGB-encoded, like three.js's default output */
        pass.action.colors[0].clear_value = (sg_color){ tri_linear_to_srgb(c.r), tri_linear_to_srgb(c.g), tri_linear_to_srgb(c.b), a };
        pass.action.depth.load_action = SG_LOADACTION_CLEAR;
        pass.action.depth.clear_value = 1.0f;
        pass.swapchain = sglue_swapchain();
        pass.label = "trident-swapchain";
        sg_begin_pass(&pass);
        r->passOpen = true;
    }

    for (int i = 0; i < r->opaqueCount; i++) tri__draw_item(r, &r->opaque[i], camera);
    for (int i = 0; i < r->transparentCount; i++) tri__draw_item(r, &r->transparent[i], camera);
    r->info.programs = TRI_PROG_COUNT;
    r->info.pipelines = r->pipelineCount;
}

/* -------------------------------------------------------------------------- */
/* Animation loop                                                              */
/* -------------------------------------------------------------------------- */

static void tri__renderer_frame(double timeMs) {
    TriRenderer* r = tri__renderer;
    r->passOpen = false;
    r->info.calls = 0;
    r->info.triangles = 0;
    if (r->loop) r->loop(timeMs, r->loopUser);
    if (!r->passOpen) {
        /* nothing rendered this frame: still present a cleared frame */
        TriColor c = r->clearColor;
        sg_pass pass = { 0 };
        pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
        pass.action.colors[0].clear_value = (sg_color){ tri_linear_to_srgb(c.r), tri_linear_to_srgb(c.g), tri_linear_to_srgb(c.b), r->clearAlpha };
        pass.swapchain = sglue_swapchain();
        sg_begin_pass(&pass);
    }
    sg_end_pass();
    sg_commit();
    r->passOpen = false;
    r->info.frame++;
}

static void tri__renderer_shutdown(void) {
    TriRenderer* r = tri__renderer;
    if (!r) return;
    /* sg_shutdown() (called right after) releases every GPU resource */
    r->gfxReady = false;
}

void tri_renderer_set_animation_loop(TriRenderer* r, TriAnimationCallback callback, void* user) {
    r->loop = callback;
    r->loopUser = user;
    if (tri__app_running()) return;
    TriAppConfig config = { 0 };
    config.width = r->width;
    config.height = r->height;
    config.highDpi = r->pixelRatio > 1.0f;
    config.sampleCount = r->params.antialias ? 4 : 1;
    config.title = r->title;
    tri__app_run(&config, tri__gfx_init, tri__renderer_frame, tri__renderer_shutdown);
}

void tri_renderer_dispose(TriRenderer* r) {
    if (!r) return;
    free(r->opaque);
    free(r->transparent);
    if (tri__renderer == r) tri__renderer = NULL;
    tri__free(r);
}
