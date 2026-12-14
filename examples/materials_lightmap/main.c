/*
    materials_lightmap -- baked light through a second uv set, and texture uv transforms.

    Not a port of a single three.js example: it exercises three.js features that baked-light
    scenes rely on, so tests/web/three_materials_lightmap.html can check them pixel for pixel:
      - geometry.setAttribute( 'uv1', ... ) and texture.channel = 1
      - material.lightMap / lightMapIntensity on Basic, Lambert, Phong and Standard materials
      - texture.offset / repeat / rotation / center (texture.matrix)

    The JavaScript is shown above each block for comparison.
*/
#include "trident.h"
#include <math.h>
#include <stdlib.h>

static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriMesh* boxes[4];

/* function checker( size, cells ) { ... return new THREE.DataTexture( data, size, size ); } */
static TriTexture* checker(int size, int cells) {
    unsigned char* data = (unsigned char*)malloc((size_t)size * size * 4);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int on = ((x * cells / size) + (y * cells / size)) & 1;
            unsigned char* p = data + (y * size + x) * 4;
            p[0] = on ? 230 : 60; p[1] = on ? 200 : 90; p[2] = on ? 150 : 140; p[3] = 255;
        }
    TriTexture* t = tri_data_texture_new(data, size, size, TRI_RGBA_FORMAT, TRI_UNSIGNED_BYTE_TYPE);
    free(data);
    return t;
}

/* A hand-made "baked" light map: a warm pool of light in one corner, dark elsewhere. */
static TriTexture* bakedLight(int size) {
    unsigned char* data = (unsigned char*)malloc((size_t)size * size * 4);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            float d = sqrtf((u - 0.3f) * (u - 0.3f) + (v - 0.7f) * (v - 0.7f));
            float l = fmaxf(0.0f, 1.0f - d * 1.6f);
            unsigned char* p = data + (y * size + x) * 4;
            p[0] = (unsigned char)(255 * l);
            p[1] = (unsigned char)(220 * l * l);
            p[2] = (unsigned char)(40 + 120 * (1 - l));
            p[3] = 255;
        }
    TriTexture* t = tri_data_texture_new(data, size, size, TRI_RGBA_FORMAT, TRI_UNSIGNED_BYTE_TYPE);
    free(data);
    return t;
}

/* uv1 = uv * 0.5 + 0.25, so the light map only lines up if channel 1 is really used */
static void addUv1(TriBufferGeometry* g) {
    TriBufferAttribute* uv = tri_buffer_geometry_get_attribute(g, "uv");
    const float* src = (const float*)uv->array;
    float* dst = (float*)malloc(sizeof(float) * 2 * uv->count);
    for (int i = 0; i < uv->count * 2; i++) dst[i] = src[i] * 0.5f + 0.25f;
    tri_buffer_geometry_set_attribute(g, "uv1", tri_buffer_attribute_new(dst, uv->count, 2));
    free(dst);
}

static void animate(double time, void* user) {
    (void)user;
    for (int i = 0; i < 4; i++) boxes[i]->rotation.y = (float)(time / 4000.0) + i * 0.4f;
    tri_renderer_render(renderer, scene, camera);
}

static void on_window_resize(void* user) {
    (void)user;
    camera->aspect = (float)tri_window_inner_width() / (float)tri_window_inner_height();
    tri_camera_update_projection_matrix(camera);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
}

int main(void) {
    scene = tri_scene_new();
    scene->background = tri_color_hex(0x10141a);
    scene->hasBackground = true;
    camera = tri_perspective_camera_new(45, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.1f, 100);
    camera->position = tri_vec3(0, 3.2f, 9);
    tri_object3d_look_at(camera, 0, 0.4f, 0);

    renderer = tri_renderer_new(NULL);
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: materials_lightmap");

    /* const map = checker( 64, 8 ); map.colorSpace = THREE.SRGBColorSpace;
       map.wrapS = map.wrapT = THREE.RepeatWrapping; map.magFilter = map.minFilter = THREE.LinearFilter;
       map.repeat.set( 2, 3 ); map.offset.set( 0.1, 0.25 ); map.rotation = 0.3; map.center.set( 0.5, 0.5 );
       map.needsUpdate = true; */
    TriTexture* map = checker(64, 8);
    map->colorSpace = TRI_SRGB_COLOR_SPACE;
    map->wrapS = map->wrapT = TRI_REPEAT_WRAPPING;
    map->magFilter = map->minFilter = TRI_LINEAR_FILTER;
    map->repeat = tri_vec2(2, 3);
    map->offset = tri_vec2(0.1f, 0.25f);
    map->rotation = 0.3f;
    map->center = tri_vec2(0.5f, 0.5f);
    map->needsUpdate = true;

    /* const lightMap = bakedLight( 32 ); lightMap.channel = 1;
       lightMap.magFilter = lightMap.minFilter = THREE.LinearFilter; lightMap.needsUpdate = true; */
    TriTexture* lightMap = bakedLight(32);
    lightMap->channel = 1;
    lightMap->magFilter = lightMap->minFilter = TRI_LINEAR_FILTER;
    lightMap->needsUpdate = true;

    /* scene.add( new THREE.AmbientLight( 0x404050, 0.5 ) );
       const sun = new THREE.DirectionalLight( 0xffffff, 1.2 ); sun.position.set( 3, 5, 4 ); scene.add( sun ); */
    tri_object3d_add(scene, tri_ambient_light_new(0x404050, 0.5f));
    TriDirectionalLight* sun = tri_directional_light_new(0xffffff, 1.2f);
    sun->position = tri_vec3(3, 5, 4);
    tri_object3d_add(scene, sun);

    /* ground: Standard, light map only (channel 0 here: a clone) */
    TriBufferGeometry* groundGeo = tri_plane_geometry_new(14, 8, 1, 1);
    addUv1(groundGeo);
    TriMeshStandardMaterial* groundMat = tri_mesh_standard_material_new();
    groundMat->color = tri_color_hex(0x9aa4b0);
    groundMat->roughness = 0.8f;
    groundMat->lightMap = lightMap;
    groundMat->lightMapIntensity = 2;
    TriMesh* ground = tri_mesh_new(groundGeo, groundMat);
    ground->rotation.x = -(float)TRI_PI / 2;
    ground->position.y = -0.6f;
    tri_object3d_add(scene, ground);

    /* four boxes: Basic, Lambert, Phong, Standard, each with map + lightMap */
    TriBufferGeometry* boxGeo = tri_box_geometry_new(1.4f, 1.4f, 1.4f, 1, 1, 1);
    addUv1(boxGeo);
    TriMeshBasicMaterial* basic = tri_mesh_basic_material_new();
    basic->map = map; basic->lightMap = lightMap; basic->lightMapIntensity = 3;
    TriMeshLambertMaterial* lambert = tri_mesh_lambert_material_new();
    lambert->map = map; lambert->lightMap = lightMap; lambert->lightMapIntensity = 1.5f;
    TriMeshPhongMaterial* phong = tri_mesh_phong_material_new();
    phong->map = map; phong->lightMap = lightMap; phong->shininess = 60;
    TriMeshStandardMaterial* standard = tri_mesh_standard_material_new();
    standard->map = map; standard->lightMap = lightMap; standard->roughness = 0.4f; standard->lightMapIntensity = 2;
    TriMaterial* mats[4] = { (TriMaterial*)basic, (TriMaterial*)lambert, (TriMaterial*)phong, (TriMaterial*)standard };
    for (int i = 0; i < 4; i++) {
        boxes[i] = tri_mesh_new(boxGeo, mats[i]);
        boxes[i]->position = tri_vec3(-3.3f + i * 2.2f, 0.4f, 0);
        boxes[i]->rotation.x = 0.35f;
        tri_object3d_add(scene, boxes[i]);
    }

    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
