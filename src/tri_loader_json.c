/* tri_loader_json.c -- BufferGeometryLoader for three.js's BufferGeometry JSON
   format (geometry.toJSON(), "type": "BufferGeometry"). Supports float
   attributes, Uint16/Uint32 indices, groups and drawRange. */
#include "tri_internal.h"
#include "tri_json.h"

static float* tri__json_float_array(const TriJson* arr, int* count) {
    *count = 0;
    if (!arr || arr->type != TRI_JSON_ARRAY) return NULL;
    float* out = (float*)tri__alloc(sizeof(float) * (size_t)(arr->count > 0 ? arr->count : 1));
    for (int i = 0; i < arr->count; i++) out[i] = (float)tri__json_number(&arr->children[i], 0);
    *count = arr->count;
    return out;
}

TriBufferGeometry* tri_buffer_geometry_loader_load(const char* path) {
    size_t size = 0;
    char* text = (char*)tri__read_file(path, &size);
    if (!text) return NULL;
    TriJson* root = tri__json_parse(text, size);
    free(text);
    if (!root) {
        TRI_LOG_ERROR("BufferGeometryLoader: '%s' is not valid JSON", path);
        return NULL;
    }
    const TriJson* data = tri__json_get(root, "data");
    const TriJson* attributes = tri__json_get(data, "attributes");
    if (!attributes || attributes->type != TRI_JSON_OBJECT) {
        TRI_LOG_ERROR("BufferGeometryLoader: '%s' has no data.attributes", path);
        tri__json_free(root);
        return NULL;
    }
    TriBufferGeometry* g = tri_buffer_geometry_new();
    for (int i = 0; i < attributes->count; i++) {
        const TriJson* a = &attributes->children[i];
        int itemSize = (int)tri__json_number(tri__json_get(a, "itemSize"), 1);
        const char* type = tri__json_string(tri__json_get(a, "type"), "Float32Array");
        int n = 0;
        float* values = tri__json_float_array(tri__json_get(a, "array"), &n);
        if (!values || itemSize <= 0) { tri__free(values); continue; }
        if (strcmp(type, "Float32Array") != 0)
            TRI_LOG_WARN("BufferGeometryLoader: attribute '%s' (%s) converted to float", a->key, type);
        TriBufferAttribute* attr = tri_buffer_attribute_new(values, n / itemSize, itemSize);
        attr->normalized = tri__json_number(tri__json_get(a, "normalized"), 0) != 0;
        tri__free(values);
        tri_buffer_geometry_set_attribute(g, a->key, attr);
    }
    const TriJson* index = tri__json_get(data, "index");
    const TriJson* indexArray = tri__json_get(index, "array");
    if (indexArray && indexArray->type == TRI_JSON_ARRAY) {
        uint32_t* idx = (uint32_t*)tri__alloc(sizeof(uint32_t) * (size_t)(indexArray->count > 0 ? indexArray->count : 1));
        for (int i = 0; i < indexArray->count; i++) idx[i] = (uint32_t)tri__json_number(&indexArray->children[i], 0);
        tri_buffer_geometry_set_index(g, tri_index_attribute_new(idx, indexArray->count));
        tri__free(idx);
    }
    const TriJson* groups = tri__json_get(data, "groups");
    if (!groups) groups = tri__json_get(data, "offsets");
    if (groups && groups->type == TRI_JSON_ARRAY) {
        for (int i = 0; i < groups->count; i++) {
            const TriJson* gr = &groups->children[i];
            tri_buffer_geometry_add_group(g, (int)tri__json_number(tri__json_get(gr, "start"), 0),
                                          (int)tri__json_number(tri__json_get(gr, "count"), 0),
                                          (int)tri__json_number(tri__json_get(gr, "materialIndex"), 0));
        }
    }
    const TriJson* drawRange = tri__json_get(data, "drawRange");
    if (drawRange) {
        g->drawRange.start = (int)tri__json_number(tri__json_get(drawRange, "start"), 0);
        double c = tri__json_number(tri__json_get(drawRange, "count"), -1);
        g->drawRange.count = (c < 0 || c > 2147483647.0) ? -1 : (int)c;
    }
    tri__json_free(root);
    return g;
}
