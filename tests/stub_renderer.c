/* Lets the CPU-side code link without sokol, for tests. */
#include "tri_internal.h"
void tri__renderer_release_attribute(TriBufferAttribute* attr) { if (attr) attr->_gpuBuffer = 0; }
void tri__renderer_release_texture(TriTexture* t) { if (t) t->_gpuImage = t->_gpuView = 0; }
void tri__renderer_release_render_target(TriRenderTarget* rt) { (void)rt; }
void tri__environment_release(TriTexture* t) { (void)t; }
void tri__renderer_release_skeleton(TriSkeleton* s) { if (s) s->_gpuImage = s->_gpuView = 0; }
