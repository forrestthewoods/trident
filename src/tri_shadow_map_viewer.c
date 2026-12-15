/* tri_shadow_map_viewer.c -- port of three.js examples/jsm/utils/ShadowMapViewer.js (MIT).
   Draws a light's shadow map on a HUD quad, using a ShaderMaterial like the original. */
#include "tri_internal.h"
#include "shaders/materials/shadow_map_viewer.glsl.h"

typedef struct TriShadowMapViewerState {
    TriLight*              light;
    TriOrthographicCamera* camera;
    TriScene*              scene;
    TriMesh*               mesh;
    TriShaderMaterial*     material;
    TriBufferGeometry*     plane;
    struct { float x, y, width, height; } frame;
} TriShadowMapViewerState;

TriShadowMapViewer* tri_shadow_map_viewer_new(void* light) {
    TriLight* l = (TriLight*)light;
    if (!l || !l->shadow) {
        TRI_LOG_ERROR("tri_shadow_map_viewer_new: light has no shadow (use a DirectionalLight or SpotLight)");
        return NULL;
    }
    TriShadowMapViewer* v = (TriShadowMapViewer*)tri__alloc(sizeof(TriShadowMapViewer));
    TriShadowMapViewerState* s = (TriShadowMapViewerState*)tri__alloc(sizeof(TriShadowMapViewerState));
    v->_state = s;
    s->light = l;
    s->frame.x = 10;
    s->frame.y = 10;
    s->frame.width = 256;
    s->frame.height = 256;

    float w = (float)tri_window_inner_width(), h = (float)tri_window_inner_height();
    s->camera = tri_orthographic_camera_new(w / -2, w / 2, h / 2, h / -2, 1, 10);
    s->camera->position = tri_vec3(0, 0, 2);
    s->scene = tri_scene_new();

    s->material = tri_shader_material_new(&tri_shader_shadow_map_viewer);
    tri_shader_material_set_float(s->material, "opacity", 1.0f);
    s->plane = tri_plane_geometry_new(s->frame.width, s->frame.height, 1, 1);
    s->mesh = tri_mesh_new(s->plane, s->material);
    tri_object3d_add(s->scene, s->mesh);

    v->enabled = true;
    v->size.width = s->frame.width;
    v->size.height = s->frame.height;
    v->position.x = s->frame.x;
    v->position.y = s->frame.y;
    return v;
}

static void tri__smv_reset_position(TriShadowMapViewer* v) {
    tri_shadow_map_viewer_set_position(v, v->position.x, v->position.y);
}

void tri_shadow_map_viewer_set_size(TriShadowMapViewer* v, float width, float height) {
    if (!v) return;
    TriShadowMapViewerState* s = v->_state;
    v->size.width = width;
    v->size.height = height;
    s->mesh->scale = tri_vec3(width / s->frame.width, height / s->frame.height, 1);
    tri__smv_reset_position(v);
}

void tri_shadow_map_viewer_set_position(TriShadowMapViewer* v, float x, float y) {
    if (!v) return;
    TriShadowMapViewerState* s = v->_state;
    v->position.x = x;
    v->position.y = y;
    float w = (float)tri_window_inner_width(), h = (float)tri_window_inner_height();
    s->mesh->position = tri_vec3(-w / 2 + v->size.width / 2 + x, h / 2 - v->size.height / 2 - y, 0);
}

void tri_shadow_map_viewer_update(TriShadowMapViewer* v) {
    if (!v) return;
    tri_shadow_map_viewer_set_position(v, v->position.x, v->position.y);
    tri_shadow_map_viewer_set_size(v, v->size.width, v->size.height);
}

void tri_shadow_map_viewer_update_for_window_resize(TriShadowMapViewer* v) {
    if (!v || !v->enabled) return;
    TriOrthographicCamera* c = v->_state->camera;
    float w = (float)tri_window_inner_width(), h = (float)tri_window_inner_height();
    c->left = w / -2;
    c->right = w / 2;
    c->top = h / 2;
    c->bottom = h / -2;
    tri_camera_update_projection_matrix(c);
    tri_shadow_map_viewer_update(v);
}

void tri_shadow_map_viewer_render(TriShadowMapViewer* v, TriRenderer* renderer) {
    if (!v || !v->enabled) return;
    TriShadowMapViewerState* s = v->_state;
    /* the light's map exists after the first render with shadows */
    TriRenderTarget* map = s->light->shadow ? s->light->shadow->map : NULL;
    if (!map) return;
    tri_shader_material_set_texture(s->material, "tDiffuse", map->texture);
    bool userAutoClear = renderer->autoClear;
    renderer->autoClear = false; /* to allow render overlay */
    tri_renderer_clear_depth(renderer);
    tri_renderer_render(renderer, s->scene, s->camera);
    renderer->autoClear = userAutoClear;
}

void tri_shadow_map_viewer_dispose(TriShadowMapViewer* v) {
    if (!v) return;
    TriShadowMapViewerState* s = v->_state;
    tri_object3d_free(s->scene);
    tri_object3d_free(s->camera);
    tri_buffer_geometry_dispose(s->plane);
    tri_material_dispose(s->material);
    tri__free(s);
    tri__free(v);
}
