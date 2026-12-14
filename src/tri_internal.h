/* tri_internal.h -- shared declarations for trident's implementation files.
   Not part of the public API. */
#ifndef TRI_INTERNAL_H
#define TRI_INTERNAL_H

#include "trident.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRI_MAGIC_OBJECT3D 0x54524F42u /* 'TROB' */
#define TRI_MAGIC_MATERIAL 0x54524D41u /* 'TRMA' */
#define TRI_MAGIC_GEOMETRY 0x54524745u /* 'TRGE' */
#define TRI_MAGIC_TEXTURE  0x54525458u /* 'TRTX' */
#define TRI_MAGIC_TARGET   0x54525254u /* 'TRRT' */

#define TRI_LOG_ERROR(...) (fprintf(stderr, "[trident] error: " __VA_ARGS__), fputc('\n', stderr))
#define TRI_LOG_WARN(...)  (fprintf(stderr, "[trident] warning: " __VA_ARGS__), fputc('\n', stderr))
#define TRI_LOG_WARN_ONCE(...) do { static int tri__warned_; if (!tri__warned_) { tri__warned_ = 1; TRI_LOG_WARN(__VA_ARGS__); } } while (0)

void*    tri__alloc(size_t size); /* zeroed; aborts on failure */
void     tri__free(void* ptr);
uint32_t tri__next_id(void);

TriObject3D* tri__as_object3d(void* object, const char* func);
TriMaterial* tri__as_material(void* material, const char* func);
bool         tri__is_camera(const TriObject3D* object);
bool         tri__is_light(const TriObject3D* object);
bool         tri__is_mesh(const TriObject3D* object);
/* Brings rotation and quaternion in sync, whichever changed last wins. */
void         tri__sync_rotation(TriObject3D* object);

/* GPU-side release; implemented by the renderer. */
void tri__renderer_release_attribute(TriBufferAttribute* attr);
void tri__renderer_release_texture(TriTexture* texture);
void tri__renderer_release_render_target(TriRenderTarget* target);
/* Environment caches (tri_environment.c): cube / PMREM render targets made from a texture. */
void tri__environment_release(TriTexture* texture);
/* Growable arrays used by the geometry generators (tri_geometry.c) */
typedef struct { float* data; int len, cap; } TriFloatArray;
typedef struct { uint32_t* data; int len, cap; } TriIndexArray;
typedef struct {
    TriFloatArray vertices, normals, uvs;
    TriIndexArray indices;
} TriGeometryBuilder;
void tri__fa_push(TriFloatArray* a, float v);
void tri__ia_push(TriIndexArray* a, uint32_t v);
/* sets index, position, normal and uv on g and frees the builder's arrays */
TriBufferGeometry* tri__builder_finish(TriGeometryBuilder* b, TriBufferGeometry* g);

/* mapbox earcut (tri_earcut.c): data = x,y pairs; returns the index count, *triangles malloc'd */
int tri__earcut(const double* data, int dataLen, const int* holeIndices, int holeCount, int** triangles);

#define TRI_MAX_DEFERRED 32
/* Queues fn to run at the start of the first frame when the GPU isn't up yet; returns
   false (and does nothing) when it is, so the caller runs the work now. */
bool tri__renderer_defer(TriRenderer* r, void (*fn)(void* user), void* user);
void tri__renderer_cancel_deferred(TriRenderer* r, void* user);
void tri__renderer_release_skeleton(TriSkeleton* skeleton);
float tri__tone_mapping_id(TriToneMapping toneMapping);
void* tri__object_new(size_t size, TriObjectType objectType, const char* type);
void tri__skeleton_helper_update(TriSkeletonHelper* helper);
TriRenderTarget* tri__environment_cube(TriRenderer* renderer, TriTexture* texture);
TriRenderTarget* tri__environment_pmrem(TriRenderer* renderer, TriTexture* texture);

/* Textures (tri_texture.c) */
TriTexture* tri__texture_new(void);
const TriPassMethods* tri__output_pass_vtable(void);
const TriPassMethods* tri__render_pass_vtable(void);
uint16_t    tri__f32_to_f16(float f);
float       tri__f16_to_f32(uint16_t h);
size_t      tri__texel_size(const TriTexture* t); /* bytes per texel */
int         tri__texture_channels(TriPixelFormat format);

/* Files: resolves `path` against the asset root (the executable's directory on
   desktop, the preloaded file system on the web) and reads it whole. */
void* tri__read_file(const char* path, size_t* size);

/* App layer (tri_app.c), wrapping sokol_app. */
typedef struct TriAppConfig {
    int  width, height;
    bool highDpi;
    int  sampleCount;
    const char* title;
} TriAppConfig;

typedef void (*TriAppGfxInit)(void);
typedef void (*TriAppFrame)(double timeMs);
typedef void (*TriAppShutdown)(void);

void tri__app_run(const TriAppConfig* config, TriAppGfxInit init, TriAppFrame frame, TriAppShutdown shutdown);
bool tri__app_running(void);
double tri__now_ms(void);                       /* monotonic milliseconds */
void tri__app_show_stats(float fps, float ms);  /* desktop: shown in the window title */


/* overlay UI (tri_ui.c) */
void tri__ui_on_event(const TriEvent* ev);
bool tri__ui_pending(void);
void tri__ui_render(int colorFormat, int depthFormat, int sampleCount, int width, int height);
void tri__ui_end_frame(void);

#endif
