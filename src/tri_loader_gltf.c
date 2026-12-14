/* tri_loader_gltf.c -- glTF 2.0 loading with cgltf, following three.js's GLTFLoader (MIT)
   for how glTF maps onto three.js objects: node hierarchy, BufferGeometry attribute names,
   MeshStandardMaterial parameters, texture color spaces and samplers. */
#include "tri_internal.h"
#include "../third_party/cgltf/cgltf.h"
#include <string.h>

typedef struct TriGLTFBuilder {
    TriGLTF*     out;
    cgltf_data*  data;
    const char*  dir;             /* directory of the .gltf, with a trailing slash */
    TriMaterial** materials;      /* per glTF material, plus a default at the end */
    /* textures cached by (glTF texture index, color space) */
    TriTexture** textureCache;    /* 2 per texture */
    /* geometry per (mesh, primitive) */
    TriBufferGeometry*** geometries;
} TriGLTFBuilder;

static void tri__gltf_push(void*** arr, int* count, void* item) {
    *arr = (void**)realloc(*arr, sizeof(void*) * (size_t)(*count + 1));
    if (!*arr) abort();
    (*arr)[(*count)++] = item;
}

/* WEBGL_FILTERS / WEBGL_WRAPPINGS: the GL enums map onto three.js constants */
static TriTextureFilter tri__gltf_filter(int gl, TriTextureFilter fallback) {
    switch (gl) {
    case 9728: return TRI_NEAREST_FILTER;
    case 9729: return TRI_LINEAR_FILTER;
    case 9984: return TRI_NEAREST_MIPMAP_NEAREST_FILTER;
    case 9985: return TRI_LINEAR_MIPMAP_NEAREST_FILTER;
    case 9986: return TRI_NEAREST_MIPMAP_LINEAR_FILTER;
    case 9987: return TRI_LINEAR_MIPMAP_LINEAR_FILTER;
    default: return fallback;
    }
}

static TriWrapping tri__gltf_wrap(int gl) {
    switch (gl) {
    case 33071: return TRI_CLAMP_TO_EDGE_WRAPPING;
    case 33648: return TRI_MIRRORED_REPEAT_WRAPPING;
    default: return TRI_REPEAT_WRAPPING;
    }
}

static char* tri__gltf_dirname(const char* path);

static TriTexture* tri__gltf_texture(TriGLTFBuilder* b, const cgltf_texture_view* view, TriColorSpace colorSpace) {
    const cgltf_texture* tex = view->texture;
    if (!tex || !tex->image) return NULL;
    size_t index = (size_t)(tex - b->data->textures);
    int slot = (int)index * 2 + (colorSpace == TRI_SRGB_COLOR_SPACE ? 1 : 0);
    if (b->textureCache[slot]) return b->textureCache[slot];
    const cgltf_image* img = tex->image;
    TriTexture* t = NULL;
    if (img->buffer_view) {
        const uint8_t* bytes = cgltf_buffer_view_data(img->buffer_view);
        if (bytes) t = tri_texture_loader_load_memory(bytes, img->buffer_view->size);
    } else if (img->uri && strncmp(img->uri, "data:", 5) == 0) {
        void* decoded = NULL;
        const char* comma = strchr(img->uri, ',');
        if (comma) {
            size_t len = strlen(comma + 1);
            size_t size = len / 4 * 3;
            while (len > 0 && comma[len] == '=') { len--; size--; }
            if (cgltf_load_buffer_base64(&(cgltf_options){ 0 }, size, comma + 1, &decoded) == cgltf_result_success) {
                t = tri_texture_loader_load_memory(decoded, size);
                free(decoded);
            }
        }
    } else if (img->uri) {
        /* relative to the .gltf file */
        size_t len = strlen(b->dir) + strlen(img->uri) + 1;
        char* full = (char*)malloc(len);
        if (!full) abort();
        snprintf(full, len, "%s%s", b->dir, img->uri);
        cgltf_decode_uri(full + strlen(b->dir));
        t = tri_texture_loader_load(full);
        free(full);
    }
    if (!t) {
        TRI_LOG_WARN("GLTFLoader: could not load texture %d", (int)index);
        return NULL;
    }
    /* GLTFLoader: texture.flipY = false; sampler or defaults (Linear / LinearMipmapLinear / Repeat) */
    t->flipY = false;
    t->colorSpace = colorSpace;
    const cgltf_sampler* s = tex->sampler;
    t->magFilter = tri__gltf_filter(s ? s->mag_filter : 0, TRI_LINEAR_FILTER);
    t->minFilter = tri__gltf_filter(s ? s->min_filter : 0, TRI_LINEAR_MIPMAP_LINEAR_FILTER);
    t->wrapS = tri__gltf_wrap(s ? s->wrap_s : 10497);
    t->wrapT = tri__gltf_wrap(s ? s->wrap_t : 10497);
    if (tex->name) snprintf(t->name, sizeof(t->name), "%s", tex->name);
    if (view->texcoord != 0) TRI_LOG_WARN("GLTFLoader: texCoord %d is not supported (uses uv)", view->texcoord);
    if (view->has_transform) TRI_LOG_WARN("GLTFLoader: KHR_texture_transform is not supported yet");
    b->textureCache[slot] = t;
    tri__gltf_push((void***)&b->out->_textures, &b->out->_textureCount, t);
    return t;
}

/* GLTFLoader.loadMaterial */
static TriMaterial* tri__gltf_material(TriGLTFBuilder* b, const cgltf_material* gm) {
    if (gm && gm->unlit) {
        TriMeshBasicMaterial* m = tri_mesh_basic_material_new();
        if (gm->has_pbr_metallic_roughness) {
            const cgltf_pbr_metallic_roughness* pbr = &gm->pbr_metallic_roughness;
            m->color = tri_color_rgb(pbr->base_color_factor[0], pbr->base_color_factor[1], pbr->base_color_factor[2]);
            m->opacity = pbr->base_color_factor[3];
            m->map = tri__gltf_texture(b, &pbr->base_color_texture, TRI_SRGB_COLOR_SPACE);
        }
        TriMaterial* base = (TriMaterial*)m;
        if (gm->double_sided) base->side = TRI_DOUBLE_SIDE;
        if (gm->alpha_mode == cgltf_alpha_mode_blend) { base->transparent = true; base->depthWrite = false; }
        else if (gm->alpha_mode == cgltf_alpha_mode_mask) base->alphaTest = gm->alpha_cutoff;
        if (gm->name) snprintf(base->name, sizeof(base->name), "%s", gm->name);
        return base;
    }
    TriMeshStandardMaterial* m = tri_mesh_standard_material_new();
    if (!gm) {
        /* createDefaultMaterial: color 0xFFFFFF, emissive 0, metalness 1, roughness 1, double sided false */
        m->metalness = 1;
        m->roughness = 1;
        return (TriMaterial*)m;
    }
    /* factors are linear (Color.setRGB(..., LinearSRGBColorSpace)) */
    m->metalness = 1;
    m->roughness = 1;
    if (gm->has_pbr_metallic_roughness) {
        const cgltf_pbr_metallic_roughness* pbr = &gm->pbr_metallic_roughness;
        m->color = tri_color_rgb(pbr->base_color_factor[0], pbr->base_color_factor[1], pbr->base_color_factor[2]);
        m->opacity = pbr->base_color_factor[3];
        m->map = tri__gltf_texture(b, &pbr->base_color_texture, TRI_SRGB_COLOR_SPACE);
        m->metalness = pbr->metallic_factor;
        m->roughness = pbr->roughness_factor;
        TriTexture* mr = tri__gltf_texture(b, &pbr->metallic_roughness_texture, TRI_NO_COLOR_SPACE);
        m->metalnessMap = mr;
        m->roughnessMap = mr;
    }
    if (gm->double_sided) m->side = TRI_DOUBLE_SIDE;
    if (gm->alpha_mode == cgltf_alpha_mode_blend) {
        m->transparent = true;
        m->depthWrite = false; /* see three.js #17706 */
    } else if (gm->alpha_mode == cgltf_alpha_mode_mask) {
        m->alphaTest = gm->alpha_cutoff;
    }
    if (gm->normal_texture.texture) {
        m->normalMap = tri__gltf_texture(b, &gm->normal_texture, TRI_NO_COLOR_SPACE);
        float sc = gm->normal_texture.scale;
        m->normalScale = tri_vec2(sc, sc);
    }
    if (gm->occlusion_texture.texture) {
        m->aoMap = tri__gltf_texture(b, &gm->occlusion_texture, TRI_NO_COLOR_SPACE);
        m->aoMapIntensity = gm->occlusion_texture.scale;
    }
    m->emissive = tri_color_rgb(gm->emissive_factor[0], gm->emissive_factor[1], gm->emissive_factor[2]);
    if (gm->emissive_texture.texture) m->emissiveMap = tri__gltf_texture(b, &gm->emissive_texture, TRI_SRGB_COLOR_SPACE);
    if (gm->has_emissive_strength) m->emissiveIntensity = gm->emissive_strength.emissive_strength;
    if (gm->name) snprintf(m->name, sizeof(m->name), "%s", gm->name);
    return (TriMaterial*)m;
}

static const char* tri__gltf_attribute_name(const cgltf_attribute* a) {
    switch (a->type) {
    case cgltf_attribute_type_position: return "position";
    case cgltf_attribute_type_normal: return "normal";
    case cgltf_attribute_type_tangent: return "tangent";
    case cgltf_attribute_type_texcoord: return a->index == 0 ? "uv" : (a->index == 1 ? "uv1" : (a->index == 2 ? "uv2" : "uv3"));
    case cgltf_attribute_type_color: return a->index == 0 ? "color" : NULL;
    case cgltf_attribute_type_joints: return a->index == 0 ? "skinIndex" : NULL;
    case cgltf_attribute_type_weights: return a->index == 0 ? "skinWeight" : NULL;
    default: return NULL;
    }
}

/* GLTFLoader.loadGeometries / addPrimitiveAttributes. Attributes are converted to Float32
   (normalized integers are de-normalized), as trident's renderer reads floats. */
static TriBufferGeometry* tri__gltf_geometry(const cgltf_primitive* prim) {
    TriBufferGeometry* g = tri_buffer_geometry_new();
    for (cgltf_size i = 0; i < prim->attributes_count; i++) {
        const cgltf_attribute* a = &prim->attributes[i];
        const char* name = tri__gltf_attribute_name(a);
        if (!name || !a->data) continue;
        int comps = (int)cgltf_num_components(a->data->type);
        int count = (int)a->data->count;
        float* f = (float*)malloc(sizeof(float) * (size_t)comps * (size_t)count);
        if (!f) abort();
        cgltf_accessor_unpack_floats(a->data, f, (cgltf_size)comps * (cgltf_size)count);
        tri_buffer_geometry_set_attribute(g, name, tri_buffer_attribute_new(f, count, comps));
        free(f);
    }
    if (prim->indices) {
        int count = (int)prim->indices->count;
        uint32_t* idx = (uint32_t*)malloc(sizeof(uint32_t) * (size_t)count);
        if (!idx) abort();
        cgltf_accessor_unpack_indices(prim->indices, idx, sizeof(uint32_t), (cgltf_size)count);
        tri_buffer_geometry_set_index(g, tri_index_attribute_new(idx, count));
        free(idx);
    }
    if (prim->targets_count) TRI_LOG_WARN("GLTFLoader: morph targets are not supported yet");
    return g;
}

static TriObject3D* tri__gltf_mesh(TriGLTFBuilder* b, const cgltf_mesh* gmesh) {
    size_t meshIndex = (size_t)(gmesh - b->data->meshes);
    TriObject3D* meshes[64];
    int n = 0;
    for (cgltf_size p = 0; p < gmesh->primitives_count && n < 64; p++) {
        const cgltf_primitive* prim = &gmesh->primitives[p];
        if (prim->type != cgltf_primitive_type_triangles) {
            TRI_LOG_WARN("GLTFLoader: only triangle primitives are supported");
            continue;
        }
        TriBufferGeometry* geometry = b->geometries[meshIndex][p];
        TriMaterial* material = prim->material ? b->materials[prim->material - b->data->materials]
                                               : b->materials[b->data->materials_count];
        bool hasNormals = tri_buffer_geometry_get_attribute(geometry, "normal") != NULL;
        bool hasTangents = tri_buffer_geometry_get_attribute(geometry, "tangent") != NULL;
        bool hasColors = tri_buffer_geometry_get_attribute(geometry, "color") != NULL;
        /* assignFinalMaterial: derivative tangents flip normalScale.y; vertex colors; flat shading */
        if (!hasTangents || hasColors || !hasNormals) {
            TriMaterial* m;
            size_t size = material->materialType == TRI_MESH_STANDARD_MATERIAL ? sizeof(TriMeshStandardMaterial) : sizeof(TriMeshBasicMaterial);
            m = (TriMaterial*)tri__alloc(size);
            memcpy(m, material, size);
            m->id = tri__next_id();
            if (hasColors) m->vertexColors = true;
            if (!hasNormals) m->flatShading = true;
            if (!hasTangents && m->materialType == TRI_MESH_STANDARD_MATERIAL) {
                TriMeshStandardMaterial* sm = (TriMeshStandardMaterial*)m;
                sm->normalScale.y = -sm->normalScale.y;
            }
            tri__gltf_push((void***)&b->out->_materials, &b->out->_materialCount, m);
            material = m;
        }
        TriMesh* mesh = tri_mesh_new(geometry, material);
        if (gmesh->name) {
            if (gmesh->primitives_count > 1) {
                char nm[64];
                snprintf(nm, sizeof(nm), "%s_%d", gmesh->name, (int)p);
                tri_object3d_set_name(mesh, nm);
            } else {
                tri_object3d_set_name(mesh, gmesh->name);
            }
        }
        meshes[n++] = (TriObject3D*)mesh;
    }
    if (n == 1) return meshes[0];
    TriGroup* group = tri_group_new();
    if (gmesh->name) tri_object3d_set_name(group, gmesh->name);
    for (int i = 0; i < n; i++) tri_object3d_add(group, meshes[i]);
    return (TriObject3D*)group;
}

/* GLTFLoader.loadNode / buildNodeHierarchy */
static TriObject3D* tri__gltf_node(TriGLTFBuilder* b, const cgltf_node* node) {
    TriObject3D* o = node->mesh ? tri__gltf_mesh(b, node->mesh) : (TriObject3D*)tri_object3d_new();
    if (node->camera) TRI_LOG_WARN("GLTFLoader: cameras are not loaded yet");
    if (node->name) tri_object3d_set_name(o, node->name);
    else if (node->mesh && node->mesh->name) tri_object3d_set_name(o, node->mesh->name);
    if (node->has_matrix) {
        TriMatrix4 m;
        memcpy(m.elements, node->matrix, sizeof(float) * 16);
        tri_object3d_apply_matrix4(o, &m);
    } else {
        if (node->has_translation) o->position = tri_vec3(node->translation[0], node->translation[1], node->translation[2]);
        if (node->has_rotation) {
            TriQuaternion q = { node->rotation[0], node->rotation[1], node->rotation[2], node->rotation[3] };
            o->quaternion = q;
        }
        if (node->has_scale) o->scale = tri_vec3(node->scale[0], node->scale[1], node->scale[2]);
    }
    for (cgltf_size i = 0; i < node->children_count; i++) tri_object3d_add(o, tri__gltf_node(b, node->children[i]));
    return o;
}

static char* tri__gltf_dirname(const char* path) {
    char* dir = (char*)malloc(strlen(path) + 1);
    if (!dir) abort();
    strcpy(dir, path);
    char* slash = strrchr(dir, '/');
    if (slash) slash[1] = 0;
    else dir[0] = 0;
    return dir;
}

TriGLTF* tri_gltf_loader_load(const char* path) {
    size_t size = 0;
    void* bytes = tri__read_file(path, &size);
    if (!bytes) return NULL;
    cgltf_options options;
    memset(&options, 0, sizeof(options));
    cgltf_data* data = NULL;
    cgltf_result r = cgltf_parse(&options, bytes, size, &data);
    if (r != cgltf_result_success) {
        TRI_LOG_ERROR("GLTFLoader: could not parse '%s' (cgltf error %d)", path, (int)r);
        free(bytes);
        return NULL;
    }
    /* external buffers: resolved relative to the file through tri__read_file's search */
    for (cgltf_size i = 0; i < data->buffers_count; i++) {
        cgltf_buffer* buf = &data->buffers[i];
        if (buf->data || !buf->uri) continue;
        if (strncmp(buf->uri, "data:", 5) == 0) {
            const char* comma = strchr(buf->uri, ',');
            if (comma) cgltf_load_buffer_base64(&options, buf->size, comma + 1, &buf->data);
        } else {
            char* dir = tri__gltf_dirname(path);
            size_t len = strlen(dir) + strlen(buf->uri) + 1;
            char* full = (char*)malloc(len);
            if (!full) abort();
            snprintf(full, len, "%s%s", dir, buf->uri);
            cgltf_decode_uri(full + strlen(dir));
            size_t bsize = 0;
            buf->data = tri__read_file(full, &bsize);
            buf->data_free_method = cgltf_data_free_method_memory_free;
            free(full);
            free(dir);
        }
        if (!buf->data) {
            TRI_LOG_ERROR("GLTFLoader: missing buffer '%s'", buf->uri);
            cgltf_free(data);
            free(bytes);
            return NULL;
        }
    }
    if (data->bin && data->buffers_count > 0 && !data->buffers[0].data) data->buffers[0].data = (void*)data->bin;

    TriGLTF* out = (TriGLTF*)tri__alloc(sizeof(TriGLTF));
    TriGLTFBuilder b;
    memset(&b, 0, sizeof(b));
    b.out = out;
    b.data = data;
    char* dir = tri__gltf_dirname(path);
    b.dir = dir;
    b.textureCache = (TriTexture**)tri__alloc(sizeof(TriTexture*) * (data->textures_count * 2 + 1));
    b.materials = (TriMaterial**)tri__alloc(sizeof(TriMaterial*) * (data->materials_count + 1));
    for (cgltf_size i = 0; i <= data->materials_count; i++) {
        b.materials[i] = tri__gltf_material(&b, i < data->materials_count ? &data->materials[i] : NULL);
        tri__gltf_push((void***)&out->_materials, &out->_materialCount, b.materials[i]);
    }
    b.geometries = (TriBufferGeometry***)tri__alloc(sizeof(TriBufferGeometry**) * (data->meshes_count + 1));
    for (cgltf_size m = 0; m < data->meshes_count; m++) {
        b.geometries[m] = (TriBufferGeometry**)tri__alloc(sizeof(TriBufferGeometry*) * (data->meshes[m].primitives_count + 1));
        for (cgltf_size p = 0; p < data->meshes[m].primitives_count; p++) {
            b.geometries[m][p] = tri__gltf_geometry(&data->meshes[m].primitives[p]);
            tri__gltf_push((void***)&out->_geometries, &out->_geometryCount, b.geometries[m][p]);
        }
    }
    if (data->skins_count) TRI_LOG_WARN("GLTFLoader: skins are not loaded yet");
    if (data->animations_count) TRI_LOG_WARN("GLTFLoader: animations are not loaded yet");

    out->sceneCount = (int)data->scenes_count;
    out->scenes = (TriGroup**)tri__alloc(sizeof(TriGroup*) * (data->scenes_count + 1));
    for (cgltf_size s = 0; s < data->scenes_count; s++) {
        TriGroup* group = tri_group_new();
        if (data->scenes[s].name) tri_object3d_set_name(group, data->scenes[s].name);
        for (cgltf_size n = 0; n < data->scenes[s].nodes_count; n++)
            tri_object3d_add(group, tri__gltf_node(&b, data->scenes[s].nodes[n]));
        out->scenes[s] = group;
    }
    if (data->scenes_count == 0) {
        /* no scenes: three.js shows nothing either; give an empty group */
        out->scenes[0] = tri_group_new();
        out->sceneCount = 1;
    }
    out->scene = data->scene ? out->scenes[data->scene - data->scenes] : out->scenes[0];

    for (cgltf_size m = 0; m < data->meshes_count; m++) tri__free(b.geometries[m]);
    tri__free(b.geometries);
    tri__free(b.materials);
    tri__free(b.textureCache);
    free(dir);
    cgltf_free(data);
    free(bytes);
    return out;
}

void tri_gltf_dispose(TriGLTF* gltf) {
    if (!gltf) return;
    for (int s = 0; s < gltf->sceneCount; s++) {
        TriGroup* g = gltf->scenes[s];
        if (g->parent) tri_object3d_remove(g->parent, g);
        tri_object3d_free(g);
    }
    for (int i = 0; i < gltf->_geometryCount; i++) tri_buffer_geometry_dispose(gltf->_geometries[i]);
    for (int i = 0; i < gltf->_materialCount; i++) tri_material_dispose(gltf->_materials[i]);
    for (int i = 0; i < gltf->_textureCount; i++) tri_texture_dispose(gltf->_textures[i]);
    free(gltf->_geometries);
    free(gltf->_materials);
    free(gltf->_textures);
    tri__free(gltf->scenes);
    tri__free(gltf);
}
