/* Lets the CPU-side code link without sokol, for tests. */
#include "tri_internal.h"
void tri__renderer_release_attribute(TriBufferAttribute* attr) { if (attr) attr->_gpuBuffer = 0; }
