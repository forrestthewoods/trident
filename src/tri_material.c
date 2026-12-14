/* tri_material.c -- materials. Defaults match three.js. */
#include "tri_internal.h"
#include <stdio.h>
#include <string.h>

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
    m->lightMapIntensity = 1;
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
    m->lightMapIntensity = 1;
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
    m->lightMapIntensity = 1;
    return m;
}

TriMeshNormalMaterial* tri_mesh_normal_material_new(void) {
    TriMeshNormalMaterial* m = (TriMeshNormalMaterial*)tri__material_new(sizeof(TriMeshNormalMaterial), TRI_MESH_NORMAL_MATERIAL, "MeshNormalMaterial");
    m->normalScale = tri_vec2(1, 1);
    m->fog = false; /* MeshNormalMaterial ignores fog in three.js */
    return m;
}

TriLineBasicMaterial* tri_line_basic_material_new(void) {
    TriLineBasicMaterial* m = (TriLineBasicMaterial*)tri__material_new(sizeof(TriLineBasicMaterial), TRI_LINE_BASIC_MATERIAL, "LineBasicMaterial");
    m->color = tri_color_rgb(1, 1, 1);
    m->linewidth = 1;
    return m;
}

TriMeshStandardMaterial* tri_mesh_standard_material_new(void) {
    TriMeshStandardMaterial* m = (TriMeshStandardMaterial*)tri__material_new(sizeof(TriMeshStandardMaterial), TRI_MESH_STANDARD_MATERIAL, "MeshStandardMaterial");
    m->color = tri_color_rgb(1, 1, 1);
    m->roughness = 1;
    m->metalness = 0;
    m->normalScale = tri_vec2(1, 1);
    m->aoMapIntensity = 1;
    m->lightMapIntensity = 1;
    m->emissive = tri_color_rgb(0, 0, 0);
    m->emissiveIntensity = 1;
    m->envMapIntensity = 1;
    return m;
}

/* ---- ShaderMaterial ---- */

TriShaderMaterial* tri_shader_material_new(const TriShaderSource* shader) {
    TriShaderMaterial* m = (TriShaderMaterial*)tri__material_new(sizeof(TriShaderMaterial), TRI_SHADER_MATERIAL, "ShaderMaterial");
    m->fog = false;
    m->shader = shader;
    if (!shader) {
        TRI_LOG_ERROR("tri_shader_material_new: shader is NULL");
        return m;
    }
    for (int s = 0; s < 2; s++) {
        size_t size = 0;
        for (int i = 0; i < shader->uniformCount; i++) {
            const TriShaderUniformInfo* u = &shader->uniforms[i];
            if (u->stage != s) continue;
            size_t span = (size_t)u->offset + (u->type >= TRI_UNIFORM_MAT3 && u->type <= TRI_UNIFORM_MAT4 ? 64 : 16) * (u->count ? u->count : 1);
            if (span > size) size = span;
        }
        if (size) m->uniformData[s] = (uint8_t*)tri__alloc((size + 15) / 16 * 16);
    }
    if (shader->textureCount > TRI_MAX_SHADER_TEXTURES)
        TRI_LOG_ERROR("shader '%s' has %d textures (max %d)", shader->name, shader->textureCount, TRI_MAX_SHADER_TEXTURES);
    /* three.js default for mat3 uniforms the shader declares is identity; zero is fine for the rest */
    for (int i = 0; i < shader->uniformCount; i++) {
        if (shader->uniforms[i].type == TRI_UNIFORM_MAT3 || shader->uniforms[i].type == TRI_UNIFORM_MAT4) {
            TriMatrix4 id = tri_mat4_identity();
            const TriShaderUniformInfo* u = &shader->uniforms[i];
            if (m->uniformData[u->stage]) memcpy(m->uniformData[u->stage] + u->offset, id.elements, 64);
        }
    }
    return m;
}

/* Warn once per (shader, name): a missing uniform is usually set every frame. */
static bool tri__shader_warn_once(const TriShaderSource* shader, const char* name) {
    static struct { const TriShaderSource* shader; char name[48]; } seen[64];
    static int count;
    for (int i = 0; i < count; i++)
        if (seen[i].shader == shader && strncmp(seen[i].name, name, sizeof(seen[i].name) - 1) == 0) return false;
    if (count < 64) {
        seen[count].shader = shader;
        snprintf(seen[count].name, sizeof(seen[count].name), "%s", name);
        count++;
    }
    return true;
}

/* Calls fn for every uniform named `name` (a name can be in both stages). */
static bool tri__shader_uniform_write(TriShaderMaterial* m, const char* name, const char* func, int expectType,
                                      const float* values, int floats) {
    if (!m || m->materialType != TRI_SHADER_MATERIAL || !m->shader) {
        TRI_LOG_ERROR("%s: not a ShaderMaterial", func);
        return false;
    }
    bool found = false;
    for (int i = 0; i < m->shader->uniformCount; i++) {
        const TriShaderUniformInfo* u = &m->shader->uniforms[i];
        if (strcmp(u->name, name) != 0) continue;
        found = true;
        if (expectType && u->type != expectType) {
            TRI_LOG_WARN("%s: uniform '%s' of shader '%s' has another type", func, name, m->shader->name);
            return false;
        }
        uint8_t* dst = m->uniformData[u->stage] + u->offset;
        if (u->type == TRI_UNIFORM_MAT3) {
            /* std140 mat3 is three vec4 columns; stored in a mat4 */
            float* f = (float*)dst;
            for (int c = 0; c < 3; c++)
                for (int r = 0; r < 3; r++) f[c * 4 + r] = values[c * 3 + r];
        } else {
            memcpy(dst, values, sizeof(float) * (size_t)floats);
        }
    }
    if (!found && tri__shader_warn_once(m->shader, name))
        TRI_LOG_WARN("%s: shader '%s' has no uniform '%s'", func, m->shader->name, name);
    return found;
}

bool tri_shader_material_set_float(TriShaderMaterial* m, const char* name, float v) {
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_float", TRI_UNIFORM_FLOAT, &v, 1);
}
bool tri_shader_material_set_int(TriShaderMaterial* m, const char* name, int v) {
    float f = (float)v;
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_int", TRI_UNIFORM_INT, &f, 1);
}
bool tri_shader_material_set_bool(TriShaderMaterial* m, const char* name, bool v) {
    float f = v ? 1.0f : 0.0f;
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_bool", TRI_UNIFORM_BOOL, &f, 1);
}
bool tri_shader_material_set_vec2(TriShaderMaterial* m, const char* name, TriVector2 v) {
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_vec2", TRI_UNIFORM_VEC2, &v.x, 2);
}
bool tri_shader_material_set_vec3(TriShaderMaterial* m, const char* name, TriVector3 v) {
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_vec3", TRI_UNIFORM_VEC3, &v.x, 3);
}
bool tri_shader_material_set_vec4(TriShaderMaterial* m, const char* name, TriVector4 v) {
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_vec4", TRI_UNIFORM_VEC4, &v.x, 4);
}
bool tri_shader_material_set_color(TriShaderMaterial* m, const char* name, TriColor v) {
    float f[3] = { v.r, v.g, v.b };
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_color", TRI_UNIFORM_VEC3, f, 3);
}
bool tri_shader_material_set_mat3(TriShaderMaterial* m, const char* name, const TriMatrix3* v) {
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_mat3", TRI_UNIFORM_MAT3, v->elements, 9);
}
bool tri_shader_material_set_mat4(TriShaderMaterial* m, const char* name, const TriMatrix4* v) {
    return tri__shader_uniform_write(m, name, "tri_shader_material_set_mat4", TRI_UNIFORM_MAT4, v->elements, 16);
}

bool tri_shader_material_set_array(TriShaderMaterial* m, const char* name, int first, int count, const float* values) {
    if (!m || m->materialType != TRI_SHADER_MATERIAL || !m->shader) return false;
    bool found = false;
    for (int i = 0; i < m->shader->uniformCount; i++) {
        const TriShaderUniformInfo* u = &m->shader->uniforms[i];
        if (strcmp(u->name, name) != 0) continue;
        found = true;
        int stride = u->type == TRI_UNIFORM_MAT4 ? 16 : 4;
        if (u->type != TRI_UNIFORM_VEC4 && u->type != TRI_UNIFORM_MAT4) {
            TRI_LOG_WARN("tri_shader_material_set_array: '%s' is not a vec4 or mat4 array", name);
            return false;
        }
        if (first < 0 || first + count > u->count) {
            TRI_LOG_WARN("tri_shader_material_set_array: '%s' has %d elements", name, u->count);
            return false;
        }
        memcpy(m->uniformData[u->stage] + u->offset + (size_t)first * (size_t)stride * 4, values, sizeof(float) * (size_t)(count * stride));
    }
    if (!found) TRI_LOG_WARN("tri_shader_material_set_array: shader '%s' has no uniform '%s'", m->shader->name, name);
    return found;
}

bool tri_shader_material_set_texture(TriShaderMaterial* m, const char* name, TriTexture* texture) {
    if (!m || m->materialType != TRI_SHADER_MATERIAL || !m->shader) return false;
    bool found = false;
    for (int i = 0; i < m->shader->textureCount && i < TRI_MAX_SHADER_TEXTURES; i++) {
        if (strcmp(m->shader->textures[i].name, name) == 0) {
            m->textures[i] = texture;
            found = true;
        }
    }
    if (!found && tri__shader_warn_once(m->shader, name))
        TRI_LOG_WARN("tri_shader_material_set_texture: shader '%s' has no texture '%s'", m->shader->name, name);
    return found;
}

void tri_material_dispose(void* material) {
    TriMaterial* m = tri__as_material(material, "tri_material_dispose");
    if (!m) return;
    if (m->materialType == TRI_SHADER_MATERIAL) {
        TriShaderMaterial* sm = (TriShaderMaterial*)m;
        tri__free(sm->uniformData[0]);
        tri__free(sm->uniformData[1]);
    }
    m->_magic = 0;
    tri__free(m);
}
