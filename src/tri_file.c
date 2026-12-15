/* tri_file.c -- reading asset files.
   Paths in ported demos are relative ("models/json/suzanne_buffergeometry.json"),
   like URLs in three.js examples. They are looked up, in order:
     1. as given (relative to the working directory, or absolute),
     2. under $TRI_ASSET_DIR, if set,
     3. next to the executable, and in an "assets" folder next to it,
     4. under "assets/" in the working directory.
   On the web, build_web.sh preloads the example's assets into Emscripten's
   virtual file system at the root, so step 1 finds them. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "tri_internal.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

static void* tri__read_exact(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long len = ftell(f);
    if (len < 0) { fclose(f); return NULL; }
    fseek(f, 0, SEEK_SET);
    unsigned char* data = (unsigned char*)malloc((size_t)len + 1);
    if (!data) { fclose(f); return NULL; }
    size_t got = fread(data, 1, (size_t)len, f);
    fclose(f);
    if (got != (size_t)len) { free(data); return NULL; }
    data[len] = 0; /* convenient for text files */
    if (size) *size = (size_t)len;
    return data;
}

static bool tri__exe_dir(char* out, size_t cap) {
    char buf[4096];
    buf[0] = 0;
#if defined(_WIN32)
    DWORD n = GetModuleFileNameA(NULL, buf, (DWORD)sizeof(buf));
    if (n == 0 || n >= sizeof(buf)) return false;
#elif defined(__APPLE__)
    uint32_t n = (uint32_t)sizeof(buf);
    if (_NSGetExecutablePath(buf, &n) != 0) return false;
#elif defined(__linux__)
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return false;
    buf[n] = 0;
#else
    return false;
#endif
    char* slash = strrchr(buf, '/');
#if defined(_WIN32)
    char* bslash = strrchr(buf, '\\');
    if (!slash || (bslash && bslash > slash)) slash = bslash;
#endif
    if (!slash) return false;
    *slash = 0;
    snprintf(out, cap, "%s", buf);
    return true;
}

void* tri__read_file(const char* path, size_t* size) {
    if (!path || !path[0]) return NULL;
    void* data = tri__read_exact(path, size);
    if (data) return data;
    char full[4600];
    const char* env = getenv("TRI_ASSET_DIR");
    if (env && env[0]) {
        snprintf(full, sizeof(full), "%s/%s", env, path);
        if ((data = tri__read_exact(full, size))) return data;
    }
    char dir[4096];
    if (tri__exe_dir(dir, sizeof(dir))) {
        snprintf(full, sizeof(full), "%s/%s", dir, path);
        if ((data = tri__read_exact(full, size))) return data;
        snprintf(full, sizeof(full), "%s/assets/%s", dir, path);
        if ((data = tri__read_exact(full, size))) return data;
    }
    snprintf(full, sizeof(full), "assets/%s", path);
    if ((data = tri__read_exact(full, size))) return data;
    TRI_LOG_ERROR("could not read file '%s'", path);
    return NULL;
}

void* tri_file_loader_load(const char* path, size_t* size) {
    size_t n = 0;
    void* data = tri__read_file(path, &n);
    if (size) *size = data ? n : 0;
    return data;
}

void tri_file_free(void* data) { free(data); }
