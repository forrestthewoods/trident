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

#define TRI_LOG_ERROR(...) (fprintf(stderr, "[trident] error: " __VA_ARGS__), fputc('\n', stderr))
#define TRI_LOG_WARN(...)  (fprintf(stderr, "[trident] warning: " __VA_ARGS__), fputc('\n', stderr))

void*    tri__alloc(size_t size); /* zeroed; aborts on failure */
void     tri__free(void* ptr);
uint32_t tri__next_id(void);

TriObject3D* tri__as_object3d(void* object, const char* func);
TriMaterial* tri__as_material(void* material, const char* func);
bool         tri__is_camera(const TriObject3D* object);
bool         tri__is_light(const TriObject3D* object);
/* Brings rotation and quaternion in sync, whichever changed last wins. */
void         tri__sync_rotation(TriObject3D* object);

/* GPU-side release of geometry buffers; implemented by the renderer. */
void tri__renderer_release_attribute(TriBufferAttribute* attr);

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

#endif
