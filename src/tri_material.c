/* tri_material.c -- materials. Defaults match three.js. */
#include "tri_internal.h"

TriMaterial* tri__as_material(void* material, const char* func) {
    if (!material || ((TriMaterial*)material)->_magic != TRI_MAGIC_MATERIAL) {
        TRI_LOG_ERROR("%s: argument is not a Material", func);
        return NULL;
    }
    return (TriMaterial*)material;
}

static void* tri__material_new(size_t size, TriMaterialType materialType, const char* type) {
    TriMaterial* m = (TriMaterial*)tri__alloc(size);
    m->_magic = TRI_MAGIC_MATERIAL;
    m->materialType = materialType;
    m->id = tri__next_id();
    m->type = type;
    m->side = TRI_FRONT_SIDE;
    m->transparent = false;
    m->opacity = 1;
    m->depthTest = true;
    m->depthWrite = true;
    m->visible = true;
    m->blending = TRI_NORMAL_BLENDING;
    m->colorWrite = true;
    m->alphaTest = 0;
    m->fog = true;
    m->toneMapped = true;
    snprintf(m->name, sizeof(m->name), "%s", "");
    return m;
}

TriMeshBasicMaterial* tri_mesh_basic_material_new(void) {
    TriMeshBasicMaterial* m = (TriMeshBasicMaterial*)tri__material_new(sizeof(TriMeshBasicMaterial), TRI_MESH_BASIC_MATERIAL, "MeshBasicMaterial");
    m->color = tri_color_rgb(1, 1, 1);
    m->aoMapIntensity = 1;
    m->fog = true;
    return m;
}

TriMeshLambertMaterial* tri_mesh_lambert_material_new(void) {
    TriMeshLambertMaterial* m = (TriMeshLambertMaterial*)tri__material_new(sizeof(TriMeshLambertMaterial), TRI_MESH_LAMBERT_MATERIAL, "MeshLambertMaterial");
    m->color = tri_color_rgb(1, 1, 1);
    m->emissive = tri_color_rgb(0, 0, 0);
    m->emissiveIntensity = 1;
    m->normalScale = tri_vec2(1, 1);
    m->aoMapIntensity = 1;
    return m;
}

TriMeshPhongMaterial* tri_mesh_phong_material_new(void) {
    TriMeshPhongMaterial* m = (TriMeshPhongMaterial*)tri__material_new(sizeof(TriMeshPhongMaterial), TRI_MESH_PHONG_MATERIAL, "MeshPhongMaterial");
    m->color = tri_color_rgb(1, 1, 1);
    m->emissive = tri_color_rgb(0, 0, 0);
    m->emissiveIntensity = 1;
    m->specular = tri_color_hex(0x111111);
    m->shininess = 30;
    m->normalScale = tri_vec2(1, 1);
    m->aoMapIntensity = 1;
    return m;
}

TriMeshNormalMaterial* tri_mesh_normal_material_new(void) {
    TriMeshNormalMaterial* m = (TriMeshNormalMaterial*)tri__material_new(sizeof(TriMeshNormalMaterial), TRI_MESH_NORMAL_MATERIAL, "MeshNormalMaterial");
    m->normalScale = tri_vec2(1, 1);
    m->fog = false; /* MeshNormalMaterial ignores fog in three.js */
    return m;
}

TriMeshStandardMaterial* tri_mesh_standard_material_new(void) {
    TriMeshStandardMaterial* m = (TriMeshStandardMaterial*)tri__material_new(sizeof(TriMeshStandardMaterial), TRI_MESH_STANDARD_MATERIAL, "MeshStandardMaterial");
    m->color = tri_color_rgb(1, 1, 1);
    m->roughness = 1;
    m->metalness = 0;
    m->normalScale = tri_vec2(1, 1);
    m->aoMapIntensity = 1;
    m->emissive = tri_color_rgb(0, 0, 0);
    m->emissiveIntensity = 1;
    m->envMapIntensity = 1;
    return m;
}

void tri_material_dispose(void* material) {
    TriMaterial* m = tri__as_material(material, "tri_material_dispose");
    if (!m) return;
    m->_magic = 0;
    tri__free(m);
}
