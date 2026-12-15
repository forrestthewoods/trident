/*
    lighting_probe_grid -- position-dependent diffuse light from a LightProbeGrid.

    Not a port of a single three.js example: it checks trident's LightProbeGrid (three.js r187
    addons/lighting/LightProbeGridWebGL.js) pixel for pixel against
    tests/web/three_lighting_probe_grid.html. three.js fills the grid with bake(); both sides
    here fill the same atlas from hand-made L2 SH coefficients instead, so the test covers the
    atlas layout, the 3D texture and the shader's per-fragment lookup on Lambert, Phong and
    Standard materials. There are no other lights: everything you see is probe light.
*/
#include "trident.h"
#include <math.h>
#include <stdlib.h>

#define NX 6
#define NY 3
#define NZ 4

static TriScene* scene;
static TriPerspectiveCamera* camera;
static TriRenderer* renderer;
static TriMesh* spheres[3];

/* probe (ix, iy, iz): warm on the left, cool on the right, light from above, darker at the back */
static void probe_sh(int ix, int iy, int iz, float* c) {
    float fx = ix / (float)(NX - 1), fy = iy / (float)(NY - 1), fz = iz / (float)(NZ - 1);
    for (int i = 0; i < 27; i++) c[i] = 0;
    c[0] = 0.9f - 0.5f * fx; c[1] = 0.5f + 0.2f * fy; c[2] = 0.2f + 0.7f * fx;   /* c0: ambient */
    c[3] = 0.3f; c[4] = 0.25f; c[5] = 0.2f;                                         /* c1: from +y */
    c[6] = 0.2f * fz; c[7] = 0.1f * fz; c[8] = 0.05f;                               /* c2: z */
    c[9] = 0.15f - 0.3f * fx; c[10] = 0.05f; c[11] = -0.1f + 0.2f * fx;             /* c3: x */
    c[12] = 0.05f; c[13] = 0.02f; c[14] = 0.0f;                                     /* c4: xy */
    c[18] = -0.04f; c[19] = -0.03f; c[20] = -0.02f;                                 /* c6: zz */
    c[24] = 0.03f * fy; c[25] = 0.0f; c[26] = -0.03f * fy;                          /* c8: xx - yy */
}

static void animate(double time, void* user) {
    (void)user;
    for (int i = 0; i < 3; i++) spheres[i]->position.y = 0.6f + 0.3f * sinf((float)(time / 700.0) + i * 1.3f);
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
    scene->background = tri_color_hex(0x0c0e12);
    scene->hasBackground = true;
    camera = tri_perspective_camera_new(45, (float)tri_window_inner_width() / (float)tri_window_inner_height(), 0.1f, 100);
    camera->position = tri_vec3(0, 3, 8);
    tri_object3d_look_at(camera, 0, 0.6f, 0);

    renderer = tri_renderer_new(&(TriRendererParameters){ .antialias = false });
    tri_renderer_set_size(renderer, tri_window_inner_width(), tri_window_inner_height());
    tri_renderer_set_title(renderer, "trident: lighting_probe_grid");

    /* const grid = new LightProbeGridWebGL( 6, 3, 4, 6, 3, 4 ); grid.position.set( 0, 1.2, 0 ); */
    TriLightProbeGrid* grid = tri_light_probe_grid_new(6, 3, 4, NX, NY, NZ);
    grid->position = tri_vec3(0, 1.2f, 0);
    tri_light_probe_grid_update_bounding_box(grid);
    float* sh = (float*)malloc(sizeof(float) * 27 * NX * NY * NZ);
    for (int iz = 0; iz < NZ; iz++)
        for (int iy = 0; iy < NY; iy++)
            for (int ix = 0; ix < NX; ix++) probe_sh(ix, iy, iz, sh + ((iz * NY + iy) * NX + ix) * 27);
    tri_light_probe_grid_set_coefficients(grid, sh);
    free(sh);
    tri_object3d_add(scene, grid);

    /* new MeshStandardMaterial( { color: 0xb0b0b0, roughness: 0.9 } ) */
    TriMeshStandardMaterial* groundMat = tri_mesh_standard_material_new();
    groundMat->color = tri_color_hex(0xb0b0b0);
    groundMat->roughness = 0.9f;
    TriMesh* ground = tri_mesh_new(tri_plane_geometry_new(6, 4, 1, 1), groundMat);
    ground->rotation.x = -TRI_PI / 2;
    ground->position.y = -0.2f;
    tri_object3d_add(scene, ground);

    TriBufferGeometry* sphereGeo = tri_sphere_geometry_new(0.55f, 48, 24, 0, 2 * TRI_PI, 0, TRI_PI);
    TriMeshLambertMaterial* lambert = tri_mesh_lambert_material_new();
    TriMeshPhongMaterial* phong = tri_mesh_phong_material_new();
    phong->shininess = 40;
    TriMeshStandardMaterial* standard = tri_mesh_standard_material_new();
    standard->roughness = 0.5f;
    void* mats[3] = { lambert, phong, standard };
    for (int i = 0; i < 3; i++) {
        spheres[i] = tri_mesh_new(sphereGeo, mats[i]);
        spheres[i]->position = tri_vec3(-1.8f + i * 1.8f, 0.6f, 0);
        tri_object3d_add(scene, spheres[i]);
    }

    tri_window_add_resize_listener(on_window_resize, NULL);
    tri_renderer_set_animation_loop(renderer, animate, NULL);
    return 0;
}
