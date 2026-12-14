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
    TriObject3D** nodes;          /* per glTF node, once built */
    char**        nodeNames;      /* createUniqueName() result per node (NULL = no name) */
    bool*         isBone;         /* node is a skin joint */
    bool*         meshSkinned;    /* mesh is used by a node with a skin */
    TriSkeleton** skeletons;      /* per skin */
    /* createUniqueName(): names used so far and their counters */
    char**        usedNames; int* usedCounts; int usedCount, usedCap;
} TriGLTFBuilder;

/* GLTFParser.createUniqueName: sanitized, with _1, _2... for repeats. Returns a malloc'd string. */
static char* tri__gltf_unique_name(TriGLTFBuilder* b, const char* original) {
    char name[64];
    snprintf(name, sizeof(name), "%s", original ? original : "");
    tri_property_binding_sanitize_node_name(name);
    for (int i = 0; i < b->usedCount; i++) {
        if (strcmp(b->usedNames[i], name) == 0) {
            char out[80];
            snprintf(out, sizeof(out), "%s_%d", name, ++b->usedCounts[i]);
            char* r = (char*)malloc(strlen(out) + 1);
            if (!r) abort();
            strcpy(r, out);
            return r;
        }
    }
    if (b->usedCount == b->usedCap) {
        b->usedCap = b->usedCap ? b->usedCap * 2 : 64;
        b->usedNames = (char**)realloc(b->usedNames, sizeof(char*) * (size_t)b->usedCap);
        b->usedCounts = (int*)realloc(b->usedCounts, sizeof(int) * (size_t)b->usedCap);
        if (!b->usedNames || !b->usedCounts) abort();
    }
    char* stored = (char*)malloc(strlen(name) + 1);
    char* r = (char*)malloc(strlen(name) + 1);
    if (!stored || !r) abort();
    strcpy(stored, name);
    strcpy(r, name);
    b->usedNames[b->usedCount] = stored;
    b->usedCounts[b->usedCount++] = 0;
    return r;
}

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

/* GLTFLoader.assignTexture (texCoord > 0 clones with channel) and
   GLTFTextureTransformExtension.extendTexture (KHR_texture_transform) */
static TriTexture* tri__gltf_texture_view(TriGLTFBuilder* b, const cgltf_texture_view* view, TriTexture* t) {
    if (view->texcoord > 0) {
        t = tri_texture_clone(t);
        t->channel = view->texcoord;
        tri__gltf_push((void***)&b->out->_textures, &b->out->_textureCount, t);
    }
    if (!view->has_transform) return t;
    const cgltf_texture_transform* tr = &view->transform;
    bool texCoordSame = !tr->has_texcoord || tr->texcoord == t->channel;
    bool identity = tr->offset[0] == 0 && tr->offset[1] == 0 && tr->rotation == 0 && tr->scale[0] == 1 && tr->scale[1] == 1;
    if (texCoordSame && identity) return t;
    t = tri_texture_clone(t);
    tri__gltf_push((void***)&b->out->_textures, &b->out->_textureCount, t);
    if (tr->has_texcoord) t->channel = tr->texcoord;
    t->offset = tri_vec2(tr->offset[0], tr->offset[1]);
    t->rotation = tr->rotation;
    t->repeat = tri_vec2(tr->scale[0], tr->scale[1]);
    if (tr->rotation != 0) {
        /* glTF orders the transform T * R * S, three.js T * S * R: set the matrix directly */
        float c = cosf(t->rotation), s = sinf(t->rotation);
        float* e = t->matrix.elements;
        e[0] = t->repeat.x * c;  e[3] = t->repeat.y * s; e[6] = t->offset.x;
        e[1] = -t->repeat.x * s; e[4] = t->repeat.y * c; e[7] = t->offset.y;
        e[2] = 0; e[5] = 0; e[8] = 1;
        t->matrixAutoUpdate = false;
    } else {
        tri_texture_update_matrix(t);
    }
    return t;
}

static TriTexture* tri__gltf_texture(TriGLTFBuilder* b, const cgltf_texture_view* view, TriColorSpace colorSpace) {
    const cgltf_texture* tex = view->texture;
    /* EXT_texture_webp: three.js's GLTFLoader prefers the WebP source when the browser supports it */
    if (!tex || (!tex->image && !tex->webp_image)) return NULL;
    size_t index = (size_t)(tex - b->data->textures);
    int slot = (int)index * 2 + (colorSpace == TRI_SRGB_COLOR_SPACE ? 1 : 0);
    if (b->textureCache[slot]) return tri__gltf_texture_view(b, view, b->textureCache[slot]);
    const cgltf_image* img = tex->webp_image ? tex->webp_image : tex->image;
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
    b->textureCache[slot] = t;
    tri__gltf_push((void***)&b->out->_textures, &b->out->_textureCount, t);
    return tri__gltf_texture_view(b, view, t);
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
        TriMesh* mesh;
        bool skinAttrs = tri_buffer_geometry_get_attribute(geometry, "skinIndex") && tri_buffer_geometry_get_attribute(geometry, "skinWeight");
        if (b->meshSkinned[meshIndex] && !skinAttrs)
            TRI_LOG_WARN("GLTFLoader: Missing skinIndex or skinWeight attributes. Skinning disabled.");
        if (b->meshSkinned[meshIndex] && skinAttrs) {
            mesh = (TriMesh*)tri_skinned_mesh_new(geometry, material);
            /* normalize skin weights to fix malformed assets (three.js #15319) */
            tri_skinned_mesh_normalize_skin_weights((TriSkinnedMesh*)mesh);
        } else {
            mesh = tri_mesh_new(geometry, material);
        }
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

/* names are reserved the way three.js's loader does it: a node before its children, then
   skin joints that are not in the tree yet */
static void tri__gltf_reserve_names(TriGLTFBuilder* b, const cgltf_node* node) {
    size_t index = (size_t)(node - b->data->nodes);
    if (b->nodeNames[index] || !node->name) {
        /* already named (or unnamed) */
    } else {
        b->nodeNames[index] = tri__gltf_unique_name(b, node->name);
    }
    for (cgltf_size i = 0; i < node->children_count; i++) tri__gltf_reserve_names(b, node->children[i]);
    if (node->skin)
        for (cgltf_size j = 0; j < node->skin->joints_count; j++) {
            size_t ji = (size_t)(node->skin->joints[j] - b->data->nodes);
            if (!b->nodeNames[ji] && node->skin->joints[j]->name) b->nodeNames[ji] = tri__gltf_unique_name(b, node->skin->joints[j]->name);
        }
}

/* GLTFLoader._loadNodeShallow / loadNode */
static TriObject3D* tri__gltf_node(TriGLTFBuilder* b, const cgltf_node* node) {
    size_t index = (size_t)(node - b->data->nodes);
    if (b->nodes[index]) return b->nodes[index];
    TriObject3D* meshObj = node->mesh ? tri__gltf_mesh(b, node->mesh) : NULL;
    TriObject3D* o;
    if (b->isBone[index]) {
        o = (TriObject3D*)tri_bone_new();
        if (meshObj) tri_object3d_add(o, meshObj);
    } else {
        o = meshObj ? meshObj : (TriObject3D*)tri_object3d_new();
    }
    b->nodes[index] = o;
    if (node->camera) TRI_LOG_WARN("GLTFLoader: cameras are not loaded yet");
    if (b->nodeNames[index]) tri_object3d_set_name(o, b->nodeNames[index]);
    else if (node->name) tri_object3d_set_name(o, node->name);
    if (node->has_matrix) {
        TriMatrix4 m;
        memcpy(m.elements, node->matrix, sizeof(float) * 16);
        tri_object3d_apply_matrix4(o, &m);
    } else {
        if (node->has_translation) o->position = tri_vec3(node->translation[0], node->translation[1], node->translation[2]);
        if (node->has_rotation) {
            TriQuaternion q = { node->rotation[0], node->rotation[1], node->rotation[2], node->rotation[3] };
            o->quaternion = q;
            tri__sync_rotation(o);
        }
        if (node->has_scale) o->scale = tri_vec3(node->scale[0], node->scale[1], node->scale[2]);
    }
    if (node->skin) {
        /* mesh.bind(skeleton, identity) for every SkinnedMesh of this node (before children) */
        TriSkeleton* sk = b->skeletons[node->skin - b->data->skins];
        TriMatrix4 identity = tri_mat4_identity();
        if (o->objectType == TRI_SKINNED_MESH) tri_skinned_mesh_bind((TriSkinnedMesh*)o, sk, &identity);
        for (int i = 0; i < o->childrenCount; i++)
            if (o->children[i]->objectType == TRI_SKINNED_MESH) tri_skinned_mesh_bind((TriSkinnedMesh*)o->children[i], sk, &identity);
    }
    for (cgltf_size i = 0; i < node->children_count; i++) tri_object3d_add(o, tri__gltf_node(b, node->children[i]));
    return o;
}

/* GLTFLoader.loadSkin: bones are the joint nodes (built on demand) */
static TriSkeleton* tri__gltf_skin(TriGLTFBuilder* b, const cgltf_skin* skin) {
    int n = (int)skin->joints_count;
    TriBone** bones = (TriBone**)tri__alloc(sizeof(TriBone*) * (size_t)(n + 1));
    TriMatrix4* inverses = (TriMatrix4*)tri__alloc(sizeof(TriMatrix4) * (size_t)(n + 1));
    int count = 0;
    for (int i = 0; i < n; i++) {
        TriObject3D* joint = tri__gltf_node(b, skin->joints[i]);
        if (!joint) continue;
        bones[count] = (TriBone*)joint;
        inverses[count] = tri_mat4_identity();
        if (skin->inverse_bind_matrices) cgltf_accessor_read_float(skin->inverse_bind_matrices, (cgltf_size)i, inverses[count].elements, 16);
        count++;
    }
    TriSkeleton* sk = tri_skeleton_new(bones, count, inverses);
    tri__free(bones);
    tri__free(inverses);
    return sk;
}

/* GLTFLoader.loadAnimation / _createAnimationTracks */
static TriAnimationClip* tri__gltf_animation(TriGLTFBuilder* b, const cgltf_animation* anim, int animIndex) {
    char name[64];
    if (anim->name) snprintf(name, sizeof(name), "%s", anim->name);
    else snprintf(name, sizeof(name), "animation_%d", animIndex);
    TriKeyframeTrack** tracks = (TriKeyframeTrack**)tri__alloc(sizeof(TriKeyframeTrack*) * (anim->channels_count + 1));
    int trackCount = 0;
    for (cgltf_size c = 0; c < anim->channels_count; c++) {
        const cgltf_animation_channel* ch = &anim->channels[c];
        if (!ch->target_node || !ch->sampler) continue;
        TriObject3D* node = b->nodes[ch->target_node - b->data->nodes];
        if (!node) continue;
        tri_object3d_update_matrix(node);
        const char* path;
        TriKeyframeTrackType type;
        switch (ch->target_path) {
        case cgltf_animation_path_type_translation: path = "position"; type = TRI_VECTOR_KEYFRAME_TRACK; break;
        case cgltf_animation_path_type_rotation: path = "quaternion"; type = TRI_QUATERNION_KEYFRAME_TRACK; break;
        case cgltf_animation_path_type_scale: path = "scale"; type = TRI_VECTOR_KEYFRAME_TRACK; break;
        default:
            TRI_LOG_WARN_ONCE("GLTFLoader: morph target animation is not supported yet");
            continue;
        }
        const cgltf_accessor* in = ch->sampler->input;
        const cgltf_accessor* out = ch->sampler->output;
        int timeCount = (int)in->count;
        int valueCount = (int)(out->count * cgltf_num_components(out->type));
        float* times = (float*)tri__alloc(sizeof(float) * (size_t)(timeCount + 1));
        float* values = (float*)tri__alloc(sizeof(float) * (size_t)(valueCount + 1));
        cgltf_accessor_unpack_floats(in, times, (cgltf_size)timeCount);
        cgltf_accessor_unpack_floats(out, values, (cgltf_size)valueCount);
        char trackName[128];
        snprintf(trackName, sizeof(trackName), "%s.%s", node->name, path);
        TriInterpolation interp = ch->sampler->interpolation == cgltf_interpolation_type_step ? TRI_INTERPOLATE_DISCRETE : TRI_INTERPOLATE_LINEAR;
        TriKeyframeTrack* t = type == TRI_QUATERNION_KEYFRAME_TRACK
            ? tri_quaternion_keyframe_track_new(trackName, times, timeCount, values, valueCount, interp)
            : tri_vector_keyframe_track_new(trackName, times, timeCount, values, valueCount, interp);
        if (t && ch->sampler->interpolation == cgltf_interpolation_type_cubic_spline) t->_gltfCubicSpline = true;
        if (t) tracks[trackCount++] = t;
        tri__free(times);
        tri__free(values);
    }
    TriAnimationClip* clip = tri_animation_clip_new(name, -1, tracks, trackCount);
    tri__free(tracks);
    return clip;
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
    /* _markDefs: joints are Bones; meshes used by skinned nodes become SkinnedMeshes */
    b.nodes = (TriObject3D**)tri__alloc(sizeof(TriObject3D*) * (data->nodes_count + 1));
    b.nodeNames = (char**)tri__alloc(sizeof(char*) * (data->nodes_count + 1));
    b.isBone = (bool*)tri__alloc(sizeof(bool) * (data->nodes_count + 1));
    b.meshSkinned = (bool*)tri__alloc(sizeof(bool) * (data->meshes_count + 1));
    for (cgltf_size i = 0; i < data->skins_count; i++)
        for (cgltf_size j = 0; j < data->skins[i].joints_count; j++) b.isBone[data->skins[i].joints[j] - data->nodes] = true;
    for (cgltf_size i = 0; i < data->nodes_count; i++)
        if (data->nodes[i].mesh && data->nodes[i].skin) b.meshSkinned[data->nodes[i].mesh - data->meshes] = true;

    out->sceneCount = (int)data->scenes_count;
    out->scenes = (TriGroup**)tri__alloc(sizeof(TriGroup*) * (data->scenes_count + 1));
    char** sceneNames = (char**)tri__alloc(sizeof(char*) * (data->scenes_count + 1));
    for (cgltf_size sc = 0; sc < data->scenes_count; sc++) {
        if (data->scenes[sc].name) sceneNames[sc] = tri__gltf_unique_name(&b, data->scenes[sc].name);
        for (cgltf_size n = 0; n < data->scenes[sc].nodes_count; n++) tri__gltf_reserve_names(&b, data->scenes[sc].nodes[n]);
    }
    for (cgltf_size i = 0; i < data->nodes_count; i++)
        if (!b.nodeNames[i] && data->nodes[i].name) b.nodeNames[i] = tri__gltf_unique_name(&b, data->nodes[i].name);

    /* skeletons first: their joints are built (and cached) on demand */
    b.skeletons = (TriSkeleton**)tri__alloc(sizeof(TriSkeleton*) * (data->skins_count + 1));
    for (cgltf_size i = 0; i < data->skins_count; i++) {
        b.skeletons[i] = tri__gltf_skin(&b, &data->skins[i]);
        tri__gltf_push((void***)&out->_skeletons, &out->_skeletonCount, b.skeletons[i]);
    }

    for (cgltf_size sc = 0; sc < data->scenes_count; sc++) {
        TriGroup* group = tri_group_new();
        if (sceneNames[sc]) tri_object3d_set_name(group, sceneNames[sc]);
        for (cgltf_size n = 0; n < data->scenes[sc].nodes_count; n++) {
            TriObject3D* child = tri__gltf_node(&b, data->scenes[sc].nodes[n]);
            if (child->parent) TRI_LOG_WARN("GLTFLoader: node shared between scenes is not cloned yet");
            else tri_object3d_add(group, child);
        }
        out->scenes[sc] = group;
        free(sceneNames[sc]);
    }
    tri__free(sceneNames);
    if (data->scenes_count == 0) {
        /* no scenes: three.js shows nothing either; give an empty group */
        out->scenes[0] = tri_group_new();
        out->sceneCount = 1;
    }
    /* nodes that are in no scene (joints outside the tree, unused nodes) */
    for (cgltf_size i = 0; i < data->nodes_count; i++) {
        if (!b.nodes[i]) continue;
        TriObject3D* top = b.nodes[i];
        while (top->parent) top = top->parent;
        bool inScene = false;
        for (int sc = 0; sc < out->sceneCount; sc++) if ((TriObject3D*)out->scenes[sc] == top) inScene = true;
        if (!inScene) tri__gltf_push((void***)&out->_orphans, &out->_orphanCount, top);
    }

    out->animationCount = (int)data->animations_count;
    out->animations = (TriAnimationClip**)tri__alloc(sizeof(TriAnimationClip*) * (data->animations_count + 1));
    for (cgltf_size i = 0; i < data->animations_count; i++) out->animations[i] = tri__gltf_animation(&b, &data->animations[i], (int)i);

    out->scene = data->scene ? out->scenes[data->scene - data->scenes] : out->scenes[0];

    for (cgltf_size m = 0; m < data->meshes_count; m++) tri__free(b.geometries[m]);
    tri__free(b.geometries);
    for (cgltf_size i = 0; i < data->nodes_count; i++) free(b.nodeNames[i]);
    for (int i = 0; i < b.usedCount; i++) free(b.usedNames[i]);
    free(b.usedNames);
    free(b.usedCounts);
    tri__free(b.nodeNames);
    tri__free(b.nodes);
    tri__free(b.isBone);
    tri__free(b.meshSkinned);
    tri__free(b.skeletons);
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
    for (int i = 0; i < gltf->_orphanCount; i++) {
        TriObject3D* o = (TriObject3D*)gltf->_orphans[i];
        bool dup = false;
        for (int j = 0; j < i; j++) if (gltf->_orphans[j] == gltf->_orphans[i]) dup = true;
        if (!dup && !o->parent) tri_object3d_free(o);
    }
    free(gltf->_orphans);
    for (int i = 0; i < gltf->animationCount; i++) tri_animation_clip_free(gltf->animations[i]);
    tri__free(gltf->animations);
    for (int i = 0; i < gltf->_skeletonCount; i++) tri_skeleton_dispose(gltf->_skeletons[i]);
    free(gltf->_skeletons);
    for (int i = 0; i < gltf->_geometryCount; i++) tri_buffer_geometry_dispose(gltf->_geometries[i]);
    for (int i = 0; i < gltf->_materialCount; i++) tri_material_dispose(gltf->_materials[i]);
    for (int i = 0; i < gltf->_textureCount; i++) tri_texture_dispose(gltf->_textures[i]);
    free(gltf->_geometries);
    free(gltf->_materials);
    free(gltf->_textures);
    tri__free(gltf->scenes);
    tri__free(gltf);
}
