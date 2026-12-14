/* tri_geometry.c -- BufferAttribute, BufferGeometry and built-in geometries.
   The generators are adapted from three.js's BoxGeometry, PlaneGeometry and
   SphereGeometry (MIT License, see THIRD_PARTY_NOTICES.md).
   Vertex layouts, ordering and groups match three.js so UVs and normals line up
   with ported demos. */
#include "tri_internal.h"

/* -------------------------------------------------------------------------- */
/* BufferAttribute                                                             */
/* -------------------------------------------------------------------------- */

TriBufferAttribute* tri_buffer_attribute_new(const float* data, int count, int itemSize) {
    TriBufferAttribute* a = (TriBufferAttribute*)tri__alloc(sizeof(TriBufferAttribute));
    size_t bytes = sizeof(float) * (size_t)count * (size_t)itemSize;
    a->array = tri__alloc(bytes > 0 ? bytes : 1);
    if (data && bytes) memcpy(a->array, data, bytes);
    a->arrayType = TRI_FLOAT32;
    a->itemSize = itemSize;
    a->count = count;
    a->version = 1;
    return a;
}

int tri_array_type_bytes(TriArrayType type) {
    switch (type) {
    case TRI_INT8: case TRI_UINT8: return 1;
    case TRI_UINT16: case TRI_INT16: case TRI_FLOAT16: return 2;
    default: return 4;
    }
}

TriBufferAttribute* tri_buffer_attribute_new_typed(const void* data, TriArrayType type, int count, int itemSize, bool normalized) {
    TriBufferAttribute* a = (TriBufferAttribute*)tri__alloc(sizeof(TriBufferAttribute));
    size_t bytes = (size_t)tri_array_type_bytes(type) * (size_t)count * (size_t)itemSize;
    a->array = tri__alloc(bytes > 0 ? bytes : 1);
    if (data && bytes) memcpy(a->array, data, bytes);
    a->arrayType = type;
    a->itemSize = itemSize;
    a->count = count;
    a->normalized = normalized;
    a->version = 1;
    return a;
}

static float tri__half_to_float(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000) << 16, exp = (h >> 10) & 0x1f, mant = h & 0x3ff;
    float f;
    if (exp == 0) f = ldexpf((float)mant, -24);
    else if (exp == 31) f = mant ? NAN : INFINITY;
    else f = ldexpf((float)(mant | 0x400), (int)exp - 25);
    return sign ? -f : f;
}

TriBufferAttribute* tri_index_attribute_new(const uint32_t* data, int count) {
    TriBufferAttribute* a = (TriBufferAttribute*)tri__alloc(sizeof(TriBufferAttribute));
    uint32_t maxIndex = 0;
    for (int i = 0; i < count; i++) if (data[i] > maxIndex) maxIndex = data[i];
    if (maxIndex < 65535) {
        /* three.js picks Uint16 when it fits, too */
        uint16_t* arr = (uint16_t*)tri__alloc(sizeof(uint16_t) * (size_t)(count > 0 ? count : 1));
        for (int i = 0; i < count; i++) arr[i] = (uint16_t)data[i];
        a->array = arr;
        a->arrayType = TRI_UINT16;
    } else {
        uint32_t* arr = (uint32_t*)tri__alloc(sizeof(uint32_t) * (size_t)count);
        memcpy(arr, data, sizeof(uint32_t) * (size_t)count);
        a->array = arr;
        a->arrayType = TRI_UINT32;
    }
    a->itemSize = 1;
    a->count = count;
    a->version = 1;
    return a;
}

TriBufferAttribute* tri_instanced_buffer_attribute_new(const float* data, int count, int itemSize) {
    TriBufferAttribute* a = tri_buffer_attribute_new(data, count, itemSize);
    a->meshPerAttribute = 1;
    return a;
}

void tri_buffer_attribute_free(TriBufferAttribute* a) {
    if (!a) return;
    tri__renderer_release_attribute(a);
    tri__free(a->array);
    tri__free(a);
}

static float tri__attr_get(const TriBufferAttribute* a, int index, int component) {
    if (component >= a->itemSize) return 0;
    size_t i = (size_t)index * (size_t)a->itemSize + (size_t)component;
    switch (a->arrayType) {
    case TRI_FLOAT32: return ((const float*)a->array)[i];
    case TRI_UINT16: { float v = (float)((const uint16_t*)a->array)[i]; return a->normalized ? v / 65535.0f : v; }
    case TRI_UINT32: return (float)((const uint32_t*)a->array)[i];
    case TRI_INT8: { float v = (float)((const int8_t*)a->array)[i]; return a->normalized ? fmaxf(v / 127.0f, -1.0f) : v; }
    case TRI_UINT8: { float v = (float)((const uint8_t*)a->array)[i]; return a->normalized ? v / 255.0f : v; }
    case TRI_INT16: { float v = (float)((const int16_t*)a->array)[i]; return a->normalized ? fmaxf(v / 32767.0f, -1.0f) : v; }
    case TRI_FLOAT16: return tri__half_to_float(((const uint16_t*)a->array)[i]);
    }
    return 0;
}

float tri_buffer_attribute_get_x(const TriBufferAttribute* a, int i) { return tri__attr_get(a, i, 0); }
float tri_buffer_attribute_get_y(const TriBufferAttribute* a, int i) { return tri__attr_get(a, i, 1); }
float tri_buffer_attribute_get_z(const TriBufferAttribute* a, int i) { return tri__attr_get(a, i, 2); }

void tri_buffer_attribute_set_xyz(TriBufferAttribute* a, int index, float x, float y, float z) {
    if (a->arrayType != TRI_FLOAT32) return;
    float* f = (float*)a->array + (size_t)index * (size_t)a->itemSize;
    if (a->itemSize > 0) f[0] = x;
    if (a->itemSize > 1) f[1] = y;
    if (a->itemSize > 2) f[2] = z;
}

void tri_buffer_attribute_set_xyzw(TriBufferAttribute* a, int index, float x, float y, float z, float w) {
    tri_buffer_attribute_set_xyz(a, index, x, y, z);
    if (a->arrayType == TRI_FLOAT32 && a->itemSize > 3) ((float*)a->array)[(size_t)index * (size_t)a->itemSize + 3] = w;
}

/* -------------------------------------------------------------------------- */
/* BufferGeometry                                                              */
/* -------------------------------------------------------------------------- */

TriBufferGeometry* tri_buffer_geometry_new(void) {
    TriBufferGeometry* g = (TriBufferGeometry*)tri__alloc(sizeof(TriBufferGeometry));
    g->_magic = TRI_MAGIC_GEOMETRY;
    g->id = tri__next_id();
    g->type = "BufferGeometry";
    g->drawRange.start = 0;
    g->drawRange.count = -1;
    return g;
}

void tri_buffer_geometry_set_attribute(TriBufferGeometry* g, const char* name, TriBufferAttribute* attribute) {
    for (int i = 0; i < g->attributeCount; i++) {
        if (strcmp(g->attributes[i].name, name) == 0) {
            if (g->attributes[i].attribute != attribute) tri_buffer_attribute_free(g->attributes[i].attribute);
            g->attributes[i].attribute = attribute;
            return;
        }
    }
    if (g->attributeCount >= TRI_MAX_GEOMETRY_ATTRIBUTES) {
        TRI_LOG_ERROR("tri_buffer_geometry_set_attribute: too many attributes (max %d)", TRI_MAX_GEOMETRY_ATTRIBUTES);
        return;
    }
    snprintf(g->attributes[g->attributeCount].name, sizeof(g->attributes[0].name), "%s", name);
    g->attributes[g->attributeCount].attribute = attribute;
    g->attributeCount++;
}

TriBufferAttribute* tri_buffer_geometry_get_attribute(const TriBufferGeometry* g, const char* name) {
    for (int i = 0; i < g->attributeCount; i++)
        if (strcmp(g->attributes[i].name, name) == 0) return g->attributes[i].attribute;
    return NULL;
}

void tri_buffer_geometry_set_index(TriBufferGeometry* g, TriBufferAttribute* index) {
    if (g->index && g->index != index) tri_buffer_attribute_free(g->index);
    g->index = index;
}

void tri_buffer_geometry_add_group(TriBufferGeometry* g, int start, int count, int materialIndex) {
    if (g->groupCount >= TRI_MAX_GEOMETRY_GROUPS) {
        TRI_LOG_ERROR("tri_buffer_geometry_add_group: too many groups (max %d)", TRI_MAX_GEOMETRY_GROUPS);
        return;
    }
    TriGeometryGroup* gr = &g->groups[g->groupCount++];
    gr->start = start;
    gr->count = count;
    gr->materialIndex = materialIndex;
}

static uint32_t tri__index_at(const TriBufferAttribute* index, int i) {
    return index->arrayType == TRI_UINT16 ? ((const uint16_t*)index->array)[i] : ((const uint32_t*)index->array)[i];
}

void tri_buffer_geometry_compute_vertex_normals(TriBufferGeometry* g) {
    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(g, "position");
    if (!pos) return;
    TriBufferAttribute* normal = tri_buffer_geometry_get_attribute(g, "normal");
    if (!normal || normal->count != pos->count) {
        normal = tri_buffer_attribute_new(NULL, pos->count, 3);
        tri_buffer_geometry_set_attribute(g, "normal", normal);
    } else {
        memset(normal->array, 0, sizeof(float) * (size_t)normal->count * 3);
    }
    int triCount = g->index ? g->index->count / 3 : pos->count / 3;
    for (int t = 0; t < triCount; t++) {
        uint32_t ia = g->index ? tri__index_at(g->index, t * 3 + 0) : (uint32_t)(t * 3 + 0);
        uint32_t ib = g->index ? tri__index_at(g->index, t * 3 + 1) : (uint32_t)(t * 3 + 1);
        uint32_t ic = g->index ? tri__index_at(g->index, t * 3 + 2) : (uint32_t)(t * 3 + 2);
        TriVector3 a = tri_vec3(tri_buffer_attribute_get_x(pos, (int)ia), tri_buffer_attribute_get_y(pos, (int)ia), tri_buffer_attribute_get_z(pos, (int)ia));
        TriVector3 b = tri_vec3(tri_buffer_attribute_get_x(pos, (int)ib), tri_buffer_attribute_get_y(pos, (int)ib), tri_buffer_attribute_get_z(pos, (int)ib));
        TriVector3 c = tri_vec3(tri_buffer_attribute_get_x(pos, (int)ic), tri_buffer_attribute_get_y(pos, (int)ic), tri_buffer_attribute_get_z(pos, (int)ic));
        TriVector3 n = tri_vec3_cross(tri_vec3_sub(c, b), tri_vec3_sub(a, b));
        uint32_t ids[3] = { ia, ib, ic };
        for (int k = 0; k < 3; k++) {
            float* f = (float*)normal->array + ids[k] * 3;
            if (g->index) { f[0] += n.x; f[1] += n.y; f[2] += n.z; }
            else { f[0] = n.x; f[1] = n.y; f[2] = n.z; }
        }
    }
    for (int i = 0; i < normal->count; i++) {
        float* f = (float*)normal->array + i * 3;
        TriVector3 n = tri_vec3_normalize(tri_vec3(f[0], f[1], f[2]));
        f[0] = n.x; f[1] = n.y; f[2] = n.z;
    }
    normal->needsUpdate = true;
}

void tri_buffer_geometry_apply_matrix4(TriBufferGeometry* g, const TriMatrix4* m) {
    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(g, "position");
    if (pos && pos->arrayType == TRI_FLOAT32 && pos->itemSize == 3) {
        float* f = (float*)pos->array;
        for (int i = 0; i < pos->count; i++) {
            TriVector3 v = tri_vec3_apply_matrix4(tri_vec3(f[i * 3], f[i * 3 + 1], f[i * 3 + 2]), m);
            f[i * 3] = v.x; f[i * 3 + 1] = v.y; f[i * 3 + 2] = v.z;
        }
        pos->needsUpdate = true;
    }
    TriBufferAttribute* nrm = tri_buffer_geometry_get_attribute(g, "normal");
    if (nrm && nrm->arrayType == TRI_FLOAT32 && nrm->itemSize == 3) {
        TriMatrix3 nm = tri_mat3_get_normal_matrix(m);
        float* f = (float*)nrm->array;
        for (int i = 0; i < nrm->count; i++) {
            TriVector3 v = tri_vec3_normalize(tri_vec3_apply_matrix3(tri_vec3(f[i * 3], f[i * 3 + 1], f[i * 3 + 2]), &nm));
            f[i * 3] = v.x; f[i * 3 + 1] = v.y; f[i * 3 + 2] = v.z;
        }
        nrm->needsUpdate = true;
    }
}

void tri_buffer_geometry_translate(TriBufferGeometry* g, float x, float y, float z) {
    TriMatrix4 m = tri_mat4_make_translation(x, y, z);
    tri_buffer_geometry_apply_matrix4(g, &m);
}

void tri_buffer_geometry_scale(TriBufferGeometry* g, float x, float y, float z) {
    TriMatrix4 m = tri_mat4_make_scale(x, y, z);
    tri_buffer_geometry_apply_matrix4(g, &m);
}

void tri_buffer_geometry_rotate_x(TriBufferGeometry* g, float angle) {
    TriMatrix4 m = tri_mat4_make_rotation_x(angle);
    tri_buffer_geometry_apply_matrix4(g, &m);
}

void tri_buffer_geometry_rotate_y(TriBufferGeometry* g, float angle) {
    TriMatrix4 m = tri_mat4_make_rotation_y(angle);
    tri_buffer_geometry_apply_matrix4(g, &m);
}

void tri_buffer_geometry_rotate_z(TriBufferGeometry* g, float angle) {
    TriMatrix4 m = tri_mat4_make_rotation_z(angle);
    tri_buffer_geometry_apply_matrix4(g, &m);
}

void tri_buffer_geometry_compute_bounding_box(TriBufferGeometry* g, TriVector3* outMin, TriVector3* outMax) {
    TriVector3 mn = tri_vec3(INFINITY, INFINITY, INFINITY), mx = tri_vec3(-INFINITY, -INFINITY, -INFINITY);
    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(g, "position");
    if (pos) {
        for (int i = 0; i < pos->count; i++) {
            float x = tri_buffer_attribute_get_x(pos, i), y = tri_buffer_attribute_get_y(pos, i), z = tri_buffer_attribute_get_z(pos, i);
            mn.x = fminf(mn.x, x); mn.y = fminf(mn.y, y); mn.z = fminf(mn.z, z);
            mx.x = fmaxf(mx.x, x); mx.y = fmaxf(mx.y, y); mx.z = fmaxf(mx.z, z);
        }
    }
    if (outMin) *outMin = mn;
    if (outMax) *outMax = mx;
}

void tri_buffer_geometry_center(TriBufferGeometry* g) {
    TriVector3 mn, mx;
    tri_buffer_geometry_compute_bounding_box(g, &mn, &mx);
    if (!(mn.x <= mx.x)) return;
    TriVector3 c = tri_vec3_multiply_scalar(tri_vec3_add(mn, mx), 0.5f);
    tri_buffer_geometry_translate(g, -c.x, -c.y, -c.z);
}

static TriBufferAttribute* tri__attr_clone(const TriBufferAttribute* a) {
    TriBufferAttribute* c = (TriBufferAttribute*)tri__alloc(sizeof(TriBufferAttribute));
    *c = *a;
    size_t bytes = (size_t)tri_array_type_bytes(a->arrayType) * (size_t)a->count * (size_t)a->itemSize;
    c->array = tri__alloc(bytes > 0 ? bytes : 1);
    if (bytes) memcpy(c->array, a->array, bytes);
    c->_gpuBuffer = 0;
    c->_gpuVersion = 0;
    c->_gpuSize = 0;
    c->needsUpdate = false;
    c->version = 1;
    return c;
}

TriBufferGeometry* tri_buffer_geometry_clone(const TriBufferGeometry* g) {
    TriBufferGeometry* c = tri_buffer_geometry_new();
    for (int i = 0; i < g->attributeCount; i++)
        tri_buffer_geometry_set_attribute(c, g->attributes[i].name, tri__attr_clone(g->attributes[i].attribute));
    if (g->index) tri_buffer_geometry_set_index(c, tri__attr_clone(g->index));
    memcpy(c->groups, g->groups, sizeof(g->groups));
    c->groupCount = g->groupCount;
    c->drawRange = g->drawRange;
    return c;
}

TriBufferGeometry* tri_buffer_geometry_to_non_indexed(const TriBufferGeometry* g) {
    if (!g->index) {
        TRI_LOG_WARN("tri_buffer_geometry_to_non_indexed: BufferGeometry is already non-indexed.");
        return tri_buffer_geometry_clone(g);
    }
    TriBufferGeometry* c = tri_buffer_geometry_new();
    const int n = g->index->count;
    for (int i = 0; i < g->attributeCount; i++) {
        const TriBufferAttribute* a = g->attributes[i].attribute;
        if (a->arrayType != TRI_FLOAT32) {
            TRI_LOG_WARN("tri_buffer_geometry_to_non_indexed: attribute '%s' is not float32; skipped", g->attributes[i].name);
            continue;
        }
        TriBufferAttribute* b = tri_buffer_attribute_new(NULL, n, a->itemSize);
        b->normalized = a->normalized;
        for (int k = 0; k < n; k++) {
            uint32_t idx = tri__index_at(g->index, k);
            memcpy((float*)b->array + (size_t)k * (size_t)a->itemSize, (const float*)a->array + (size_t)idx * (size_t)a->itemSize,
                   sizeof(float) * (size_t)a->itemSize);
        }
        tri_buffer_geometry_set_attribute(c, g->attributes[i].name, b);
    }
    for (int i = 0; i < g->groupCount; i++) tri_buffer_geometry_add_group(c, g->groups[i].start, g->groups[i].count, g->groups[i].materialIndex);
    return c;
}

TriBufferGeometry* tri_merge_geometries(TriBufferGeometry* const* geometries, int count, bool useGroups) {
    if (count <= 0) return NULL;
    const TriBufferGeometry* first = geometries[0];
    bool indexed = first->index != NULL;
    for (int k = 1; k < count; k++) {
        const TriBufferGeometry* g = geometries[k];
        if ((g->index != NULL) != indexed || g->attributeCount != first->attributeCount) {
            TRI_LOG_ERROR("tri_merge_geometries: geometry %d doesn't match the first one (index or attribute count)", k);
            return NULL;
        }
        for (int a = 0; a < first->attributeCount; a++) {
            const TriBufferAttribute* other = tri_buffer_geometry_get_attribute(g, first->attributes[a].name);
            if (!other || other->itemSize != first->attributes[a].attribute->itemSize || other->arrayType != TRI_FLOAT32) {
                TRI_LOG_ERROR("tri_merge_geometries: geometry %d is missing attribute '%s' or it differs", k, first->attributes[a].name);
                return NULL;
            }
        }
    }
    TriBufferGeometry* out = tri_buffer_geometry_new();
    for (int a = 0; a < first->attributeCount; a++) {
        const char* name = first->attributes[a].name;
        int itemSize = first->attributes[a].attribute->itemSize;
        int total = 0;
        for (int k = 0; k < count; k++) total += tri_buffer_geometry_get_attribute(geometries[k], name)->count;
        TriBufferAttribute* merged = tri_buffer_attribute_new(NULL, total, itemSize);
        size_t offset = 0;
        for (int k = 0; k < count; k++) {
            const TriBufferAttribute* src = tri_buffer_geometry_get_attribute(geometries[k], name);
            size_t n = (size_t)src->count * (size_t)itemSize;
            memcpy((float*)merged->array + offset, src->array, n * sizeof(float));
            offset += n;
        }
        tri_buffer_geometry_set_attribute(out, name, merged);
    }
    int start = 0;
    if (indexed) {
        int total = 0;
        for (int k = 0; k < count; k++) total += geometries[k]->index->count;
        uint32_t* idx = (uint32_t*)tri__alloc(sizeof(uint32_t) * (size_t)(total > 0 ? total : 1));
        uint32_t vertexOffset = 0;
        int o = 0;
        for (int k = 0; k < count; k++) {
            const TriBufferGeometry* g = geometries[k];
            for (int i = 0; i < g->index->count; i++) idx[o++] = tri__index_at(g->index, i) + vertexOffset;
            if (useGroups) tri_buffer_geometry_add_group(out, start, g->index->count, k);
            start += g->index->count;
            vertexOffset += (uint32_t)tri_buffer_geometry_get_attribute(g, "position")->count;
        }
        tri_buffer_geometry_set_index(out, tri_index_attribute_new(idx, total));
        tri__free(idx);
    } else if (useGroups) {
        for (int k = 0; k < count; k++) {
            int n = tri_buffer_geometry_get_attribute(geometries[k], "position")->count;
            tri_buffer_geometry_add_group(out, start, n, k);
            start += n;
        }
    }
    return out;
}

void tri_buffer_geometry_dispose(TriBufferGeometry* g) {
    if (!g) return;
    for (int i = 0; i < g->attributeCount; i++) tri_buffer_attribute_free(g->attributes[i].attribute);
    tri_buffer_attribute_free(g->index);
    g->_magic = 0;
    tri__free(g);
}

/* -------------------------------------------------------------------------- */
/* Growable arrays used by the generators                                      */
/* -------------------------------------------------------------------------- */


void tri__fa_push(TriFloatArray* a, float v) {
    if (a->len == a->cap) {
        a->cap = a->cap ? a->cap * 2 : 64;
        a->data = (float*)realloc(a->data, sizeof(float) * (size_t)a->cap);
        if (!a->data) abort();
    }
    a->data[a->len++] = v;
}

void tri__ia_push(TriIndexArray* a, uint32_t v) {
    if (a->len == a->cap) {
        a->cap = a->cap ? a->cap * 2 : 64;
        a->data = (uint32_t*)realloc(a->data, sizeof(uint32_t) * (size_t)a->cap);
        if (!a->data) abort();
    }
    a->data[a->len++] = v;
}


TriBufferGeometry* tri__builder_finish(TriGeometryBuilder* b, TriBufferGeometry* g) {
    tri_buffer_geometry_set_index(g, tri_index_attribute_new(b->indices.data, b->indices.len));
    tri_buffer_geometry_set_attribute(g, "position", tri_buffer_attribute_new(b->vertices.data, b->vertices.len / 3, 3));
    tri_buffer_geometry_set_attribute(g, "normal", tri_buffer_attribute_new(b->normals.data, b->normals.len / 3, 3));
    tri_buffer_geometry_set_attribute(g, "uv", tri_buffer_attribute_new(b->uvs.data, b->uvs.len / 2, 2));
    free(b->vertices.data);
    free(b->normals.data);
    free(b->uvs.data);
    free(b->indices.data);
    return g;
}

/* -------------------------------------------------------------------------- */
/* BoxGeometry                                                                 */
/* -------------------------------------------------------------------------- */

/* u, v, w are component indices (0 = x, 1 = y, 2 = z), as in three.js buildPlane. */
static void tri__box_build_plane(TriGeometryBuilder* b, TriBufferGeometry* g, int* numberOfVertices, int* groupStart,
                                 int u, int v, int w, float udir, float vdir,
                                 float width, float height, float depth, int gridX, int gridY, int materialIndex) {
    /* double math like JavaScript, so vertices round to float32 exactly as three.js's do */
    double segmentWidth = (double)width / gridX;
    double segmentHeight = (double)height / gridY;
    double widthHalf = (double)width / 2, heightHalf = (double)height / 2, depthHalf = (double)depth / 2;
    int gridX1 = gridX + 1, gridY1 = gridY + 1;
    int vertexCounter = 0, groupCount = 0;

    for (int iy = 0; iy < gridY1; iy++) {
        double y = iy * segmentHeight - heightHalf;
        for (int ix = 0; ix < gridX1; ix++) {
            double x = ix * segmentWidth - widthHalf;
            float vec[3];
            vec[u] = (float)(x * udir);
            vec[v] = (float)(y * vdir);
            vec[w] = (float)depthHalf;
            tri__fa_push(&b->vertices, vec[0]);
            tri__fa_push(&b->vertices, vec[1]);
            tri__fa_push(&b->vertices, vec[2]);
            vec[u] = 0;
            vec[v] = 0;
            vec[w] = depth > 0 ? 1.0f : -1.0f;
            tri__fa_push(&b->normals, vec[0]);
            tri__fa_push(&b->normals, vec[1]);
            tri__fa_push(&b->normals, vec[2]);
            tri__fa_push(&b->uvs, (float)((double)ix / gridX));
            tri__fa_push(&b->uvs, (float)(1.0 - ((double)iy / gridY)));
            vertexCounter++;
        }
    }
    for (int iy = 0; iy < gridY; iy++) {
        for (int ix = 0; ix < gridX; ix++) {
            uint32_t a = (uint32_t)(*numberOfVertices + ix + gridX1 * iy);
            uint32_t bb = (uint32_t)(*numberOfVertices + ix + gridX1 * (iy + 1));
            uint32_t c = (uint32_t)(*numberOfVertices + (ix + 1) + gridX1 * (iy + 1));
            uint32_t d = (uint32_t)(*numberOfVertices + (ix + 1) + gridX1 * iy);
            tri__ia_push(&b->indices, a);
            tri__ia_push(&b->indices, bb);
            tri__ia_push(&b->indices, d);
            tri__ia_push(&b->indices, bb);
            tri__ia_push(&b->indices, c);
            tri__ia_push(&b->indices, d);
            groupCount += 6;
        }
    }
    tri_buffer_geometry_add_group(g, *groupStart, groupCount, materialIndex);
    *groupStart += groupCount;
    *numberOfVertices += vertexCounter;
}

TriBufferGeometry* tri_box_geometry_new(float width, float height, float depth,
                                        int widthSegments, int heightSegments, int depthSegments) {
    if (widthSegments < 1) widthSegments = 1;
    if (heightSegments < 1) heightSegments = 1;
    if (depthSegments < 1) depthSegments = 1;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    g->type = "BoxGeometry";
    TriGeometryBuilder b;
    memset(&b, 0, sizeof(b));
    int numberOfVertices = 0, groupStart = 0;
    enum { X = 0, Y = 1, Z = 2 };
    tri__box_build_plane(&b, g, &numberOfVertices, &groupStart, Z, Y, X, -1, -1, depth, height, width, depthSegments, heightSegments, 0);  /* px */
    tri__box_build_plane(&b, g, &numberOfVertices, &groupStart, Z, Y, X, 1, -1, depth, height, -width, depthSegments, heightSegments, 1);  /* nx */
    tri__box_build_plane(&b, g, &numberOfVertices, &groupStart, X, Z, Y, 1, 1, width, depth, height, widthSegments, depthSegments, 2);    /* py */
    tri__box_build_plane(&b, g, &numberOfVertices, &groupStart, X, Z, Y, 1, -1, width, depth, -height, widthSegments, depthSegments, 3);  /* ny */
    tri__box_build_plane(&b, g, &numberOfVertices, &groupStart, X, Y, Z, 1, -1, width, height, depth, widthSegments, heightSegments, 4);  /* pz */
    tri__box_build_plane(&b, g, &numberOfVertices, &groupStart, X, Y, Z, -1, -1, width, height, -depth, widthSegments, heightSegments, 5); /* nz */
    return tri__builder_finish(&b, g);
}

/* -------------------------------------------------------------------------- */
/* PlaneGeometry                                                               */
/* -------------------------------------------------------------------------- */

TriBufferGeometry* tri_plane_geometry_new(float width, float height, int widthSegments, int heightSegments) {
    if (widthSegments < 1) widthSegments = 1;
    if (heightSegments < 1) heightSegments = 1;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    g->type = "PlaneGeometry";
    TriGeometryBuilder b;
    memset(&b, 0, sizeof(b));
    float widthHalf = width / 2, heightHalf = height / 2;
    int gridX = widthSegments, gridY = heightSegments, gridX1 = gridX + 1, gridY1 = gridY + 1;
    float segmentWidth = width / (float)gridX, segmentHeight = height / (float)gridY;
    for (int iy = 0; iy < gridY1; iy++) {
        float y = (float)iy * segmentHeight - heightHalf;
        for (int ix = 0; ix < gridX1; ix++) {
            float x = (float)ix * segmentWidth - widthHalf;
            tri__fa_push(&b.vertices, x);
            tri__fa_push(&b.vertices, -y);
            tri__fa_push(&b.vertices, 0);
            tri__fa_push(&b.normals, 0);
            tri__fa_push(&b.normals, 0);
            tri__fa_push(&b.normals, 1);
            tri__fa_push(&b.uvs, (float)ix / (float)gridX);
            tri__fa_push(&b.uvs, 1.0f - ((float)iy / (float)gridY));
        }
    }
    for (int iy = 0; iy < gridY; iy++) {
        for (int ix = 0; ix < gridX; ix++) {
            uint32_t a = (uint32_t)(ix + gridX1 * iy);
            uint32_t bb = (uint32_t)(ix + gridX1 * (iy + 1));
            uint32_t c = (uint32_t)((ix + 1) + gridX1 * (iy + 1));
            uint32_t d = (uint32_t)((ix + 1) + gridX1 * iy);
            tri__ia_push(&b.indices, a);
            tri__ia_push(&b.indices, bb);
            tri__ia_push(&b.indices, d);
            tri__ia_push(&b.indices, bb);
            tri__ia_push(&b.indices, c);
            tri__ia_push(&b.indices, d);
        }
    }
    return tri__builder_finish(&b, g);
}

/* -------------------------------------------------------------------------- */
/* SphereGeometry                                                              */
/* -------------------------------------------------------------------------- */

TriBufferGeometry* tri_sphere_geometry_new(float radius, int widthSegments, int heightSegments,
                                           float phiStart, float phiLength, float thetaStart, float thetaLength) {
    if (widthSegments < 3) widthSegments = 3;
    if (heightSegments < 2) heightSegments = 2;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    g->type = "SphereGeometry";
    TriGeometryBuilder b;
    memset(&b, 0, sizeof(b));
    float thetaEnd = fminf(thetaStart + thetaLength, TRI_PI);
    uint32_t index = 0;
    uint32_t* grid = (uint32_t*)tri__alloc(sizeof(uint32_t) * (size_t)(widthSegments + 1) * (size_t)(heightSegments + 1));
    for (int iy = 0; iy <= heightSegments; iy++) {
        float v = (float)iy / (float)heightSegments;
        float uOffset = 0;
        if (iy == 0 && thetaStart == 0) uOffset = 0.5f / (float)widthSegments;
        else if (iy == heightSegments && thetaEnd == TRI_PI) uOffset = -0.5f / (float)widthSegments;
        for (int ix = 0; ix <= widthSegments; ix++) {
            float u = (float)ix / (float)widthSegments;
            float x = -radius * cosf(phiStart + u * phiLength) * sinf(thetaStart + v * thetaLength);
            float y = radius * cosf(thetaStart + v * thetaLength);
            float z = radius * sinf(phiStart + u * phiLength) * sinf(thetaStart + v * thetaLength);
            tri__fa_push(&b.vertices, x);
            tri__fa_push(&b.vertices, y);
            tri__fa_push(&b.vertices, z);
            TriVector3 n = tri_vec3_normalize(tri_vec3(x, y, z));
            tri__fa_push(&b.normals, n.x);
            tri__fa_push(&b.normals, n.y);
            tri__fa_push(&b.normals, n.z);
            tri__fa_push(&b.uvs, u + uOffset);
            tri__fa_push(&b.uvs, 1 - v);
            grid[iy * (widthSegments + 1) + ix] = index++;
        }
    }
    for (int iy = 0; iy < heightSegments; iy++) {
        for (int ix = 0; ix < widthSegments; ix++) {
            uint32_t a = grid[iy * (widthSegments + 1) + ix + 1];
            uint32_t bb = grid[iy * (widthSegments + 1) + ix];
            uint32_t c = grid[(iy + 1) * (widthSegments + 1) + ix];
            uint32_t d = grid[(iy + 1) * (widthSegments + 1) + ix + 1];
            if (iy != 0 || thetaStart > 0) {
                tri__ia_push(&b.indices, a);
                tri__ia_push(&b.indices, bb);
                tri__ia_push(&b.indices, d);
            }
            if (iy != heightSegments - 1 || thetaEnd < TRI_PI) {
                tri__ia_push(&b.indices, bb);
                tri__ia_push(&b.indices, c);
                tri__ia_push(&b.indices, d);
            }
        }
    }
    tri__free(grid);
    return tri__builder_finish(&b, g);
}

/* -------------------------------------------------------------------------- */
/* TorusGeometry and TorusKnotGeometry (three.js)                              */
/* -------------------------------------------------------------------------- */

TriBufferGeometry* tri_torus_geometry_new(float radius, float tube, int radialSegments, int tubularSegments, float arc) {
    TriBufferGeometry* g = tri_buffer_geometry_new();
    TriGeometryBuilder b = { 0 };
    for (int j = 0; j <= radialSegments; j++) {
        float v = (float)j / (float)radialSegments * TRI_PI * 2;
        for (int i = 0; i <= tubularSegments; i++) {
            float u = (float)i / (float)tubularSegments * arc;
            TriVector3 vertex = tri_vec3((radius + tube * cosf(v)) * cosf(u), (radius + tube * cosf(v)) * sinf(u), tube * sinf(v));
            tri__fa_push(&b.vertices, vertex.x); tri__fa_push(&b.vertices, vertex.y); tri__fa_push(&b.vertices, vertex.z);
            TriVector3 center = tri_vec3(radius * cosf(u), radius * sinf(u), 0);
            TriVector3 n = tri_vec3_normalize(tri_vec3_sub(vertex, center));
            tri__fa_push(&b.normals, n.x); tri__fa_push(&b.normals, n.y); tri__fa_push(&b.normals, n.z);
            tri__fa_push(&b.uvs, (float)i / (float)tubularSegments);
            tri__fa_push(&b.uvs, (float)j / (float)radialSegments);
        }
    }
    for (int j = 1; j <= radialSegments; j++) {
        for (int i = 1; i <= tubularSegments; i++) {
            uint32_t a = (uint32_t)((tubularSegments + 1) * j + i - 1);
            uint32_t bb = (uint32_t)((tubularSegments + 1) * (j - 1) + i - 1);
            uint32_t c = (uint32_t)((tubularSegments + 1) * (j - 1) + i);
            uint32_t d = (uint32_t)((tubularSegments + 1) * j + i);
            tri__ia_push(&b.indices, a); tri__ia_push(&b.indices, bb); tri__ia_push(&b.indices, d);
            tri__ia_push(&b.indices, bb); tri__ia_push(&b.indices, c); tri__ia_push(&b.indices, d);
        }
    }
    return tri__builder_finish(&b, g);
}

static TriVector3 tri__torus_knot_curve(float u, float p, float q, float radius) {
    float cu = cosf(u), su = sinf(u);
    float quOverP = q / p * u;
    float cs = cosf(quOverP);
    return tri_vec3(radius * (2 + cs) * 0.5f * cu, radius * (2 + cs) * su * 0.5f, radius * sinf(quOverP) * 0.5f);
}

TriBufferGeometry* tri_torus_knot_geometry_new(float radius, float tube, int tubularSegments, int radialSegments, int p, int q) {
    TriBufferGeometry* g = tri_buffer_geometry_new();
    TriGeometryBuilder b = { 0 };
    for (int i = 0; i <= tubularSegments; i++) {
        float u = (float)i / (float)tubularSegments * (float)p * TRI_PI * 2;
        TriVector3 P1 = tri__torus_knot_curve(u, (float)p, (float)q, radius);
        TriVector3 P2 = tri__torus_knot_curve(u + 0.01f, (float)p, (float)q, radius);
        TriVector3 T = tri_vec3_sub(P2, P1);
        TriVector3 N = tri_vec3_add(P2, P1);
        TriVector3 B = tri_vec3_cross(T, N);
        N = tri_vec3_cross(B, T);
        B = tri_vec3_normalize(B);
        N = tri_vec3_normalize(N);
        for (int j = 0; j <= radialSegments; j++) {
            float v = (float)j / (float)radialSegments * TRI_PI * 2;
            float cx = -tube * cosf(v);
            float cy = tube * sinf(v);
            TriVector3 vertex = tri_vec3(P1.x + (cx * N.x + cy * B.x), P1.y + (cx * N.y + cy * B.y), P1.z + (cx * N.z + cy * B.z));
            tri__fa_push(&b.vertices, vertex.x); tri__fa_push(&b.vertices, vertex.y); tri__fa_push(&b.vertices, vertex.z);
            TriVector3 n = tri_vec3_normalize(tri_vec3_sub(vertex, P1));
            tri__fa_push(&b.normals, n.x); tri__fa_push(&b.normals, n.y); tri__fa_push(&b.normals, n.z);
            tri__fa_push(&b.uvs, (float)i / (float)tubularSegments);
            tri__fa_push(&b.uvs, (float)j / (float)radialSegments);
        }
    }
    for (int j = 1; j <= tubularSegments; j++) {
        for (int i = 1; i <= radialSegments; i++) {
            uint32_t a = (uint32_t)((radialSegments + 1) * (j - 1) + (i - 1));
            uint32_t bb = (uint32_t)((radialSegments + 1) * j + (i - 1));
            uint32_t c = (uint32_t)((radialSegments + 1) * j + i);
            uint32_t d = (uint32_t)((radialSegments + 1) * (j - 1) + i);
            tri__ia_push(&b.indices, a); tri__ia_push(&b.indices, bb); tri__ia_push(&b.indices, d);
            tri__ia_push(&b.indices, bb); tri__ia_push(&b.indices, c); tri__ia_push(&b.indices, d);
        }
    }
    return tri__builder_finish(&b, g);
}

/* -------------------------------------------------------------------------- */
/* Box3                                                                        */
/* -------------------------------------------------------------------------- */

TriBox3 tri_box3(void) {
    TriBox3 b = { { INFINITY, INFINITY, INFINITY }, { -INFINITY, -INFINITY, -INFINITY } };
    return b;
}

bool tri_box3_is_empty(TriBox3 b) { return b.max.x < b.min.x || b.max.y < b.min.y || b.max.z < b.min.z; }

TriBox3 tri_box3_expand_by_point(TriBox3 b, TriVector3 p) {
    b.min.x = fminf(b.min.x, p.x); b.min.y = fminf(b.min.y, p.y); b.min.z = fminf(b.min.z, p.z);
    b.max.x = fmaxf(b.max.x, p.x); b.max.y = fmaxf(b.max.y, p.y); b.max.z = fmaxf(b.max.z, p.z);
    return b;
}

TriBox3 tri_box3_union(TriBox3 a, TriBox3 b) {
    a.min.x = fminf(a.min.x, b.min.x); a.min.y = fminf(a.min.y, b.min.y); a.min.z = fminf(a.min.z, b.min.z);
    a.max.x = fmaxf(a.max.x, b.max.x); a.max.y = fmaxf(a.max.y, b.max.y); a.max.z = fmaxf(a.max.z, b.max.z);
    return a;
}

TriBox3 tri_box3_apply_matrix4(TriBox3 b, const TriMatrix4* m) {
    if (tri_box3_is_empty(b)) return b;
    TriBox3 r = tri_box3();
    for (int i = 0; i < 8; i++) {
        TriVector3 p = tri_vec3(i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z);
        r = tri_box3_expand_by_point(r, tri_vec3_apply_matrix4(p, m));
    }
    return r;
}

static void tri__box3_expand_by_object(TriBox3* box, TriObject3D* o) {
    if (tri__is_mesh(o) && ((TriMesh*)o)->geometry && o->objectType != TRI_INSTANCED_MESH) {
        TriBox3 g;
        tri_buffer_geometry_compute_bounding_box(((TriMesh*)o)->geometry, &g.min, &g.max);
        *box = tri_box3_union(*box, tri_box3_apply_matrix4(g, &o->matrixWorld));
    }
    for (int i = 0; i < o->childrenCount; i++) tri__box3_expand_by_object(box, o->children[i]);
}

TriBox3 tri_box3_set_from_object(void* object) {
    TriBox3 box = tri_box3();
    TriObject3D* o = tri__as_object3d(object, "tri_box3_set_from_object");
    if (!o) return box;
    tri_object3d_update_matrix_world(o, false);
    tri__box3_expand_by_object(&box, o);
    return box;
}

TriVector3 tri_box3_get_size(TriBox3 b) {
    return tri_box3_is_empty(b) ? tri_vec3(0, 0, 0) : tri_vec3_sub(b.max, b.min);
}

TriVector3 tri_box3_get_center(TriBox3 b) {
    return tri_box3_is_empty(b) ? tri_vec3(0, 0, 0) : tri_vec3_multiply_scalar(tri_vec3_add(b.min, b.max), 0.5f);
}
