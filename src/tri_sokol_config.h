/* tri_sokol_config.h -- picks the sokol backend per platform. Internal.
   Override by defining one of TRI_BACKEND_GLCORE / TRI_BACKEND_D3D11 /
   TRI_BACKEND_METAL / TRI_BACKEND_GLES3 on the compiler command line. */
#ifndef TRI_SOKOL_CONFIG_H
#define TRI_SOKOL_CONFIG_H

#if defined(TRI_BACKEND_GLCORE)
    #define SOKOL_GLCORE
#elif defined(TRI_BACKEND_D3D11)
    #define SOKOL_D3D11
#elif defined(TRI_BACKEND_METAL)
    #define SOKOL_METAL
#elif defined(TRI_BACKEND_GLES3)
    #define SOKOL_GLES3
#elif defined(__EMSCRIPTEN__)
    #define SOKOL_GLES3
#elif defined(_WIN32)
    #define SOKOL_D3D11
#elif defined(__APPLE__)
    #define SOKOL_METAL
#else
    #define SOKOL_GLCORE
#endif

#define SOKOL_NO_ENTRY

#endif
