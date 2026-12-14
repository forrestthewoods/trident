/* tri_sokol.c -- the one translation unit that compiles the vendored sokol
   implementations. On macOS this file must be compiled as Objective-C
   (the build scripts pass `-x objective-c`). */
#include "tri_sokol_config.h"

#define SOKOL_IMPL
#include "sokol_gfx.h"
#include "sokol_app.h"
#include "sokol_glue.h"
#include "sokol_log.h"
#include "sokol_time.h"
