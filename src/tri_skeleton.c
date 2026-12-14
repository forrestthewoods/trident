/* tri_skeleton.c -- Bone, Skeleton, SkinnedMesh and SkeletonHelper, following three.js
   (MIT License, Copyright 2010-2026 three.js authors): objects/Skeleton.js,
   objects/SkinnedMesh.js, helpers/SkeletonHelper.js. */
#include "tri_internal.h"
#include <math.h>
#include <string.h>

TriBone* tri_bone_new(void) { return (TriBone*)tri__object_new(sizeof(TriBone), TRI_BONE, "Bone"); }

TriSkeleton* tri_skeleton_new(TriBone* const* bones, int boneCount, const TriMatrix4* boneInverses) {
    TriSkeleton* s = (TriSkeleton*)tri__alloc(sizeof(TriSkeleton));
    s->id = tri__next_id();
    if (boneCount < 0) boneCount = 0;
    s->boneCount = boneCount;
    s->bones = (TriBone**)tri__alloc(sizeof(TriBone*) * (size_t)(boneCount + 1));
    if (boneCount) memcpy(s->bones, bones, sizeof(TriBone*) * (size_t)boneCount);
    s->boneInverses = (TriMatrix4*)tri__alloc(sizeof(TriMatrix4) * (size_t)(boneCount + 1));
    /* computeBoneTexture(): the renderer always uses a bone texture */
    int size = (int)ceil(sqrt((double)boneCount * 4) / 4) * 4;
    if (size < 4) size = 4;
    s->boneTextureSize = size;
    s->boneMatrices = (float*)tri__alloc(sizeof(float) * (size_t)size * (size_t)size * 4);
    if (boneInverses) memcpy(s->boneInverses, boneInverses, sizeof(TriMatrix4) * (size_t)boneCount);
    else tri_skeleton_calculate_inverses(s);
    return s;
}

void tri_skeleton_calculate_inverses(TriSkeleton* s) {
    for (int i = 0; i < s->boneCount; i++)
        s->boneInverses[i] = s->bones[i] ? tri_mat4_invert(&s->bones[i]->matrixWorld) : tri_mat4_identity();
}

void tri_skeleton_pose(TriSkeleton* s) {
    for (int i = 0; i < s->boneCount; i++)
        if (s->bones[i]) s->bones[i]->matrixWorld = tri_mat4_invert(&s->boneInverses[i]);
    for (int i = 0; i < s->boneCount; i++) {
        TriBone* bone = s->bones[i];
        if (!bone) continue;
        if (bone->parent && bone->parent->objectType == TRI_BONE) {
            TriMatrix4 inv = tri_mat4_invert(&bone->parent->matrixWorld);
            bone->matrix = tri_mat4_multiply(&inv, &bone->matrixWorld);
        } else {
            bone->matrix = bone->matrixWorld;
        }
        tri_mat4_decompose(&bone->matrix, &bone->position, &bone->quaternion, &bone->scale);
        bone->rotation = tri_euler_set_from_quaternion(bone->quaternion, bone->rotation.order);
        bone->_syncedRotation = bone->rotation;
        bone->_syncedQuaternion = bone->quaternion;
    }
}

void tri_skeleton_update(TriSkeleton* s) {
    TriMatrix4 identity = tri_mat4_identity();
    for (int i = 0; i < s->boneCount; i++) {
        const TriMatrix4* m = s->bones[i] ? &s->bones[i]->matrixWorld : &identity;
        TriMatrix4 offset = tri_mat4_multiply(m, &s->boneInverses[i]);
        memcpy(s->boneMatrices + i * 16, offset.elements, sizeof(float) * 16);
    }
}

TriBone* tri_skeleton_get_bone_by_name(const TriSkeleton* s, const char* name) {
    for (int i = 0; i < s->boneCount; i++)
        if (s->bones[i] && strcmp(s->bones[i]->name, name) == 0) return s->bones[i];
    return NULL;
}

void tri_skeleton_dispose(TriSkeleton* s) {
    if (!s) return;
    tri__renderer_release_skeleton(s);
    tri__free(s->bones);
    tri__free(s->boneInverses);
    tri__free(s->boneMatrices);
    tri__free(s);
}

TriSkinnedMesh* tri_skinned_mesh_new(TriBufferGeometry* geometry, void* material) {
    TriSkinnedMesh* m = (TriSkinnedMesh*)tri__object_new(sizeof(TriSkinnedMesh), TRI_SKINNED_MESH, "SkinnedMesh");
    m->geometry = geometry;
    m->material = material ? tri__as_material(material, "tri_skinned_mesh_new") : NULL;
    m->bindMode = TRI_ATTACHED_BIND_MODE;
    m->bindMatrix = tri_mat4_identity();
    m->bindMatrixInverse = tri_mat4_identity();
    return m;
}

void tri_skinned_mesh_bind(TriSkinnedMesh* mesh, TriSkeleton* skeleton, const TriMatrix4* bindMatrix) {
    mesh->skeleton = skeleton;
    TriMatrix4 bm;
    if (!bindMatrix) {
        tri_object3d_update_matrix_world(mesh, true);
        tri_skeleton_calculate_inverses(skeleton);
        bm = mesh->matrixWorld;
    } else {
        bm = *bindMatrix;
    }
    mesh->bindMatrix = bm;
    mesh->bindMatrixInverse = tri_mat4_invert(&bm);
}

void tri_skinned_mesh_pose(TriSkinnedMesh* mesh) {
    if (mesh->skeleton) tri_skeleton_pose(mesh->skeleton);
}

void tri_skinned_mesh_normalize_skin_weights(TriSkinnedMesh* mesh) {
    TriBufferAttribute* w = mesh->geometry ? tri_buffer_geometry_get_attribute(mesh->geometry, "skinWeight") : NULL;
    if (!w || w->arrayType != TRI_FLOAT32 || w->itemSize != 4) return;
    float* a = (float*)w->array;
    for (int i = 0; i < w->count; i++) {
        float* v = a + i * 4;
        float len = fabsf(v[0]) + fabsf(v[1]) + fabsf(v[2]) + fabsf(v[3]); /* manhattanLength */
        float scale = 1.0f / len;
        if (isinf(scale)) { v[0] = 1; v[1] = v[2] = v[3] = 0; }
        else for (int c = 0; c < 4; c++) v[c] *= scale;
    }
    w->needsUpdate = true;
}

TriVector3 tri_skinned_mesh_get_vertex_position(const TriSkinnedMesh* mesh, int index) {
    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(mesh->geometry, "position");
    TriBufferAttribute* si = tri_buffer_geometry_get_attribute(mesh->geometry, "skinIndex");
    TriBufferAttribute* sw = tri_buffer_geometry_get_attribute(mesh->geometry, "skinWeight");
    TriVector3 v = { tri_buffer_attribute_get_x(pos, index), tri_buffer_attribute_get_y(pos, index), tri_buffer_attribute_get_z(pos, index) };
    if (!mesh->skeleton || !si || !sw) return v;
    TriVector3 base = tri_vec3_apply_matrix4(v, &mesh->bindMatrix);
    TriVector3 out = { 0, 0, 0 };
    for (int i = 0; i < 4; i++) {
        float weight = ((const float*)sw->array)[index * 4 + i];
        if (weight == 0) continue;
        int bi = (int)((const float*)si->array)[index * 4 + i];
        if (bi < 0 || bi >= mesh->skeleton->boneCount) continue;
        TriMatrix4 m = tri_mat4_multiply(&mesh->skeleton->bones[bi]->matrixWorld, &mesh->skeleton->boneInverses[bi]);
        TriVector3 p = tri_vec3_apply_matrix4(base, &m);
        out.x += p.x * weight; out.y += p.y * weight; out.z += p.z * weight;
    }
    return tri_vec3_apply_matrix4(out, &mesh->bindMatrixInverse);
}

/* SkeletonHelper */

static void tri__collect_bones(TriObject3D* o, TriBone*** list, int* count, int* cap) {
    if (o->objectType == TRI_BONE) {
        if (*count == *cap) {
            *cap = *cap ? *cap * 2 : 32;
            TriBone** n = (TriBone**)tri__alloc(sizeof(TriBone*) * (size_t)*cap);
            if (*list) memcpy(n, *list, sizeof(TriBone*) * (size_t)*count);
            tri__free(*list);
            *list = n;
        }
        (*list)[(*count)++] = (TriBone*)o;
    }
    for (int i = 0; i < o->childrenCount; i++) tri__collect_bones(o->children[i], list, count, cap);
}

TriSkeletonHelper* tri_skeleton_helper_new(void* object) {
    TriObject3D* root = tri__as_object3d(object, "tri_skeleton_helper_new");
    if (!root) return NULL;
    TriSkeletonHelper* h = (TriSkeletonHelper*)tri__object_new(sizeof(TriSkeletonHelper), TRI_SKELETON_HELPER, "SkeletonHelper");
    int cap = 0;
    tri__collect_bones(root, &h->bones, &h->boneCount, &cap);
    int pairs = 0;
    for (int i = 0; i < h->boneCount; i++)
        if (h->bones[i]->parent && h->bones[i]->parent->objectType == TRI_BONE) pairs++;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    tri_buffer_geometry_set_attribute(g, "position", tri_buffer_attribute_new(NULL, pairs * 2, 3));
    TriBufferAttribute* col = tri_buffer_attribute_new(NULL, pairs * 2, 3);
    for (int j = 0; j < pairs * 2; j += 2) { /* setColors(0x0000ff, 0x00ff00) */
        tri_buffer_attribute_set_xyz(col, j, 0, 0, 1);
        tri_buffer_attribute_set_xyz(col, j + 1, 0, 1, 0);
    }
    tri_buffer_geometry_set_attribute(g, "color", col);
    TriLineBasicMaterial* m = tri_line_basic_material_new();
    m->vertexColors = true;
    m->depthTest = false;
    m->depthWrite = false;
    m->toneMapped = false;
    m->transparent = true;
    h->geometry = g;
    h->material = (TriMaterial*)m;
    h->root = root;
    h->matrix = root->matrixWorld;
    h->matrixAutoUpdate = false;
    return h;
}

void tri__skeleton_helper_update(TriSkeletonHelper* h) {
    TriBufferAttribute* position = tri_buffer_geometry_get_attribute(h->geometry, "position");
    TriMatrix4 inv = tri_mat4_invert(&h->root->matrixWorld);
    for (int i = 0, j = 0; i < h->boneCount; i++) {
        TriBone* bone = h->bones[i];
        if (!(bone->parent && bone->parent->objectType == TRI_BONE)) continue;
        TriMatrix4 bm = tri_mat4_multiply(&inv, &bone->matrixWorld);
        TriVector3 v = tri_vec3_set_from_matrix_position(&bm);
        tri_buffer_attribute_set_xyz(position, j, v.x, v.y, v.z);
        bm = tri_mat4_multiply(&inv, &bone->parent->matrixWorld);
        v = tri_vec3_set_from_matrix_position(&bm);
        tri_buffer_attribute_set_xyz(position, j + 1, v.x, v.y, v.z);
        j += 2;
    }
    position->needsUpdate = true;
    h->matrix = h->root->matrixWorld;
    h->matrixWorldNeedsUpdate = true;
}
