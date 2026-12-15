/* tri_app.c -- window, main loop and timing, on top of sokol_app.
   Plays the role of the browser's `window` and requestAnimationFrame for
   ported three.js code.

   Test hooks (environment variables, desktop only):
     TRI_FIXED_TIMESTEP_MS=16.6667   animation time advances by this much every frame
     TRI_SCREENSHOT=out.ppm          after TRI_SCREENSHOT_FRAME frames (default 60),
                                     save the frame as binary PPM and quit (GL backends)
     TRI_MAX_FRAMES=N                quit after N frames
   On the web the same hooks come from the page URL:
     page.html?fixedStep=16.6667&stopFrame=90
   renders 90 frames with a fixed clock, then freezes and sets window.triStopped = true. */
#include "tri_internal.h"
#include "tri_sokol_config.h"
#include "sokol_gfx.h"
#include "sokol_app.h"
#include "sokol_glue.h"
#include "sokol_log.h"
#include "sokol_time.h"

#if defined(__EMSCRIPTEN__)
    #include <emscripten.h>
    #include <GLES3/gl3.h>
    #define TRI_HAS_GL_READBACK 1
#elif defined(SOKOL_GLCORE) && defined(__linux__)
    #include <GL/gl.h>
    #define TRI_HAS_GL_READBACK 1
#endif

#define TRI_MAX_RESIZE_LISTENERS 16
#define TRI_MAX_INPUT_LISTENERS 16

static struct {
    bool           running;
    TriAppConfig   config;
    char           title[128];
    TriAppGfxInit  init;
    TriAppFrame    frame;
    TriAppShutdown shutdown;
    uint64_t       startTicks;
    int            frameCount;
    double         fixedStepMs;
    const char*    screenshotPath;
    int            screenshotFrame;
    int            maxFrames;
    int            stopFrame;
    struct { TriEventCallback cb; void* user; } resizeListeners[TRI_MAX_RESIZE_LISTENERS];
    int            resizeListenerCount;
    struct { TriInputCallback cb; void* user; } inputListeners[TRI_MAX_INPUT_LISTENERS];
    int            inputListenerCount;
    int            mouseButtons;   /* DOM-style bitmask */
    bool           keyDown[512];   /* by sokol key code */
    bool           pointerLocked;  /* last state reported with TRI_EVENT_POINTER_LOCK_CHANGE */
    float          lastX, lastY;
} tri__app;

#if defined(__EMSCRIPTEN__)
EM_JS(int, tri__js_inner_width, (void), { return window.innerWidth; });
EM_JS(int, tri__js_inner_height, (void), { return window.innerHeight; });
EM_JS(double, tri__js_device_pixel_ratio, (void), { return window.devicePixelRatio || 1; });
EM_JS(double, tri__js_query_number, (const char* name), {
    var v = new URLSearchParams(window.location.search).get(UTF8ToString(name));
    return v === null ? 0 : Number(v);
});
EM_JS(void, tri__js_mark_stopped, (void), { window.triStopped = true; });
EM_JS(int, tri__js_query_string, (const char* name, char* out, int outSize), {
    var v = new URLSearchParams(window.location.search).get(UTF8ToString(name));
    if (v === null) return 0;
    stringToUTF8(v, out, outSize);
    return 1;
});
#endif

bool tri__app_running(void) { return tri__app.running; }

double tri__now_ms(void) {
    static bool setup = false;
    if (!setup) { stm_setup(); setup = true; }
    return stm_ms(stm_now());
}

const char* tri_url_search_param(const char* name) {
    static char values[8][256];
    static int slot;
    if (!name || !name[0]) return NULL;
    char* out = values[slot];
    slot = (slot + 1) % 8;
#if defined(__EMSCRIPTEN__)
    return tri__js_query_string(name, out, (int)sizeof(values[0])) ? out : NULL;
#else
    char env[128];
    snprintf(env, sizeof(env), "TRI_URL_%s", name);
    const char* v = getenv(env);
    if (!v) return NULL;
    snprintf(out, sizeof(values[0]), "%s", v);
    return out;
#endif
}

double tri_performance_now(void) {
    if (tri__app.fixedStepMs > 0) return tri__app.fixedStepMs * tri__app.frameCount;
    if (!tri__app.running) return tri__now_ms();
    return stm_ms(stm_since(tri__app.startTicks));
}

void tri__app_show_stats(float fps, float ms) {
    if (!tri__app.running) return;
    char title[200];
    snprintf(title, sizeof(title), "%s  |  %d FPS (%.1f ms)", tri__app.title, (int)(fps + 0.5f), (double)ms);
    sapp_set_window_title(title);
}

static void tri__write_screenshot(const char* path) {
#if defined(TRI_HAS_GL_READBACK)
    int w = sapp_width(), h = sapp_height();
    uint8_t* pixels = (uint8_t*)tri__alloc((size_t)w * (size_t)h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    FILE* f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (int y = h - 1; y >= 0; y--) { /* GL rows are bottom-up */
            for (int x = 0; x < w; x++) fwrite(&pixels[((size_t)y * (size_t)w + (size_t)x) * 4], 1, 3, f);
        }
        fclose(f);
        printf("[trident] wrote screenshot %s (%dx%d)\n", path, w, h);
    } else {
        TRI_LOG_ERROR("could not write screenshot %s", path);
    }
    tri__free(pixels);
#else
    (void)path;
    TRI_LOG_WARN("TRI_SCREENSHOT is only supported on GL backends");
#endif
}

static void tri__app_init_cb(void) {
    sg_setup(&(sg_desc){
        .environment = sglue_environment(),
        .logger.func = slog_func,
        /* cube render targets with mipmaps use one attachment view per face and level */
        .buffer_pool_size = 8192,   /* one per geometry attribute and index; scenes have many meshes */
        .image_pool_size = 1024,
        .view_pool_size = 4096,
        .pipeline_pool_size = 512,
    });
    stm_setup();
    tri__app.startTicks = stm_now();
    tri__app.running = true;
    if (tri__app.init) tri__app.init();
}

static void tri__dispatch_input(TriEvent* ev, uint32_t modifiers);

static void tri__app_frame_cb(void) {
    if (tri__app.stopFrame > 0 && tri__app.frameCount >= tri__app.stopFrame) return; /* frozen (web tests) */
    double timeMs = tri__app.fixedStepMs > 0 ? tri__app.fixedStepMs * tri__app.frameCount
                                             : stm_ms(stm_since(tri__app.startTicks));
    if (sapp_mouse_locked() != tri__app.pointerLocked) {
        /* document 'pointerlockchange' */
        tri__app.pointerLocked = sapp_mouse_locked();
        TriEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = TRI_EVENT_POINTER_LOCK_CHANGE;
        tri__dispatch_input(&ev, 0);
    }
    if (tri__app.frame) tri__app.frame(timeMs);
    tri__app.frameCount++;
    if (tri__app.screenshotPath && tri__app.frameCount == tri__app.screenshotFrame) {
        tri__write_screenshot(tri__app.screenshotPath);
        sapp_request_quit();
    }
    if (tri__app.maxFrames > 0 && tri__app.frameCount >= tri__app.maxFrames) sapp_request_quit();
#if defined(__EMSCRIPTEN__)
    if (tri__app.stopFrame > 0 && tri__app.frameCount == tri__app.stopFrame) tri__js_mark_stopped();
#endif
}

static void tri__app_cleanup_cb(void) {
    if (tri__app.shutdown) tri__app.shutdown();
    sg_shutdown();
    tri__app.running = false;
}

static void tri__dispatch_input(TriEvent* ev, uint32_t modifiers) {
    ev->ctrlKey = (modifiers & SAPP_MODIFIER_CTRL) != 0;
    ev->shiftKey = (modifiers & SAPP_MODIFIER_SHIFT) != 0;
    ev->altKey = (modifiers & SAPP_MODIFIER_ALT) != 0;
    ev->metaKey = (modifiers & SAPP_MODIFIER_SUPER) != 0;
    tri__ui_on_event(ev);
    for (int i = 0; i < tri__app.inputListenerCount; i++)
        tri__app.inputListeners[i].cb(ev, tri__app.inputListeners[i].user);
}

/* sokol key code -> DOM KeyboardEvent.code */
static const char* tri__dom_code(int k) {
    static char buf[16][8];
    static int slot;
    if (k >= 'A' && k <= 'Z') { char* b = buf[slot++ & 15]; b[0] = 'K'; b[1] = 'e'; b[2] = 'y'; b[3] = (char)k; b[4] = 0; return b; }
    if (k >= '0' && k <= '9') { char* b = buf[slot++ & 15]; memcpy(b, "Digit", 5); b[5] = (char)k; b[6] = 0; return b; }
    if (k >= SAPP_KEYCODE_F1 && k <= SAPP_KEYCODE_F12) {
        static const char* f[12] = { "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12" };
        return f[k - SAPP_KEYCODE_F1];
    }
    if (k >= SAPP_KEYCODE_KP_0 && k <= SAPP_KEYCODE_KP_9) {
        static const char* n[10] = { "Numpad0", "Numpad1", "Numpad2", "Numpad3", "Numpad4", "Numpad5", "Numpad6", "Numpad7", "Numpad8", "Numpad9" };
        return n[k - SAPP_KEYCODE_KP_0];
    }
    switch (k) {
    case SAPP_KEYCODE_SPACE: return "Space";
    case SAPP_KEYCODE_APOSTROPHE: return "Quote";
    case SAPP_KEYCODE_COMMA: return "Comma";
    case SAPP_KEYCODE_MINUS: return "Minus";
    case SAPP_KEYCODE_PERIOD: return "Period";
    case SAPP_KEYCODE_SLASH: return "Slash";
    case SAPP_KEYCODE_SEMICOLON: return "Semicolon";
    case SAPP_KEYCODE_EQUAL: return "Equal";
    case SAPP_KEYCODE_LEFT_BRACKET: return "BracketLeft";
    case SAPP_KEYCODE_BACKSLASH: return "Backslash";
    case SAPP_KEYCODE_RIGHT_BRACKET: return "BracketRight";
    case SAPP_KEYCODE_GRAVE_ACCENT: return "Backquote";
    case SAPP_KEYCODE_ESCAPE: return "Escape";
    case SAPP_KEYCODE_ENTER: return "Enter";
    case SAPP_KEYCODE_TAB: return "Tab";
    case SAPP_KEYCODE_BACKSPACE: return "Backspace";
    case SAPP_KEYCODE_INSERT: return "Insert";
    case SAPP_KEYCODE_DELETE: return "Delete";
    case SAPP_KEYCODE_RIGHT: return "ArrowRight";
    case SAPP_KEYCODE_LEFT: return "ArrowLeft";
    case SAPP_KEYCODE_DOWN: return "ArrowDown";
    case SAPP_KEYCODE_UP: return "ArrowUp";
    case SAPP_KEYCODE_PAGE_UP: return "PageUp";
    case SAPP_KEYCODE_PAGE_DOWN: return "PageDown";
    case SAPP_KEYCODE_HOME: return "Home";
    case SAPP_KEYCODE_END: return "End";
    case SAPP_KEYCODE_CAPS_LOCK: return "CapsLock";
    case SAPP_KEYCODE_LEFT_SHIFT: return "ShiftLeft";
    case SAPP_KEYCODE_LEFT_CONTROL: return "ControlLeft";
    case SAPP_KEYCODE_LEFT_ALT: return "AltLeft";
    case SAPP_KEYCODE_LEFT_SUPER: return "MetaLeft";
    case SAPP_KEYCODE_RIGHT_SHIFT: return "ShiftRight";
    case SAPP_KEYCODE_RIGHT_CONTROL: return "ControlRight";
    case SAPP_KEYCODE_RIGHT_ALT: return "AltRight";
    case SAPP_KEYCODE_RIGHT_SUPER: return "MetaRight";
    case SAPP_KEYCODE_KP_DECIMAL: return "NumpadDecimal";
    case SAPP_KEYCODE_KP_DIVIDE: return "NumpadDivide";
    case SAPP_KEYCODE_KP_MULTIPLY: return "NumpadMultiply";
    case SAPP_KEYCODE_KP_SUBTRACT: return "NumpadSubtract";
    case SAPP_KEYCODE_KP_ADD: return "NumpadAdd";
    case SAPP_KEYCODE_KP_ENTER: return "NumpadEnter";
    default: return "Unidentified";
    }
}

/* sokol button -> DOM MouseEvent.button / .buttons bit */
static int tri__dom_button(sapp_mousebutton b) { return b == SAPP_MOUSEBUTTON_RIGHT ? 2 : (b == SAPP_MOUSEBUTTON_MIDDLE ? 1 : 0); }
static int tri__dom_buttons_bit(int button) { return button == 0 ? 1 : (button == 2 ? 2 : 4); }

static void tri__app_event_cb(const sapp_event* e) {
    float scale = sapp_dpi_scale();
    if (scale <= 0) scale = 1;
    TriEvent ev;
    memset(&ev, 0, sizeof(ev));
    switch (e->type) {
    case SAPP_EVENTTYPE_RESIZED:
        for (int i = 0; i < tri__app.resizeListenerCount; i++)
            tri__app.resizeListeners[i].cb(tri__app.resizeListeners[i].user);
        return;
    case SAPP_EVENTTYPE_MOUSE_DOWN:
    case SAPP_EVENTTYPE_MOUSE_UP:
    case SAPP_EVENTTYPE_MOUSE_MOVE: {
        ev.clientX = e->mouse_x / scale;
        ev.clientY = e->mouse_y / scale;
        ev.movementX = e->mouse_dx / scale;
        ev.movementY = e->mouse_dy / scale;
        ev.pointerId = 0;
        if (e->type == SAPP_EVENTTYPE_MOUSE_MOVE) {
            ev.type = TRI_EVENT_POINTER_MOVE;
        } else {
            ev.button = tri__dom_button(e->mouse_button);
            if (e->type == SAPP_EVENTTYPE_MOUSE_DOWN) {
                tri__app.mouseButtons |= tri__dom_buttons_bit(ev.button);
                ev.type = TRI_EVENT_POINTER_DOWN;
            } else {
                tri__app.mouseButtons &= ~tri__dom_buttons_bit(ev.button);
                ev.type = TRI_EVENT_POINTER_UP;
            }
        }
        ev.buttons = tri__app.mouseButtons;
        tri__dispatch_input(&ev, e->modifiers);
        return;
    }
    case SAPP_EVENTTYPE_MOUSE_SCROLL:
        ev.type = TRI_EVENT_WHEEL;
        ev.clientX = e->mouse_x / scale;
        ev.clientY = e->mouse_y / scale;
        ev.deltaY = -e->scroll_y * 100.0f; /* one wheel notch ~ 100 CSS pixels, like browsers */
        ev.buttons = tri__app.mouseButtons;
        tri__dispatch_input(&ev, e->modifiers);
        return;
    case SAPP_EVENTTYPE_TOUCHES_BEGAN:
    case SAPP_EVENTTYPE_TOUCHES_MOVED:
    case SAPP_EVENTTYPE_TOUCHES_ENDED:
    case SAPP_EVENTTYPE_TOUCHES_CANCELLED:
        for (int i = 0; i < e->num_touches; i++) {
            const sapp_touchpoint* t = &e->touches[i];
            if (!t->changed) continue;
            memset(&ev, 0, sizeof(ev));
            ev.type = e->type == SAPP_EVENTTYPE_TOUCHES_BEGAN ? TRI_EVENT_POINTER_DOWN
                    : (e->type == SAPP_EVENTTYPE_TOUCHES_MOVED ? TRI_EVENT_POINTER_MOVE : TRI_EVENT_POINTER_UP);
            ev.clientX = t->pos_x / scale;
            ev.clientY = t->pos_y / scale;
            ev.pointerId = (int)(t->identifier % 100000) + 1;
            ev.button = 0;
            ev.buttons = ev.type == TRI_EVENT_POINTER_UP ? 0 : 1;
            tri__dispatch_input(&ev, 0);
        }
        return;
    case SAPP_EVENTTYPE_KEY_DOWN:
    case SAPP_EVENTTYPE_KEY_UP:
        ev.type = e->type == SAPP_EVENTTYPE_KEY_DOWN ? TRI_EVENT_KEY_DOWN : TRI_EVENT_KEY_UP;
        ev.keyCode = (int)e->key_code;
        ev.code = tri__dom_code(ev.keyCode);
        ev.repeat = e->key_repeat;
        if (ev.type == TRI_EVENT_KEY_DOWN) tri__app.keyDown[ev.keyCode & 511] = true;
        else tri__app.keyDown[ev.keyCode & 511] = false;
        tri__dispatch_input(&ev, e->modifiers);
#if !defined(__EMSCRIPTEN__)
        /* browsers leave pointer lock on Escape; do the same on the desktop */
        if (ev.type == TRI_EVENT_KEY_DOWN && ev.keyCode == SAPP_KEYCODE_ESCAPE && sapp_mouse_locked()) sapp_lock_mouse(false);
#endif
        return;
    case SAPP_EVENTTYPE_UNFOCUSED:
        memset(tri__app.keyDown, 0, sizeof(tri__app.keyDown));
        return;
    default:
        return;
    }
}

void tri_document_request_pointer_lock(void) { if (tri__app.running) sapp_lock_mouse(true); }
void tri_document_exit_pointer_lock(void) { if (tri__app.running) sapp_lock_mouse(false); }
bool tri_document_pointer_locked(void) { return tri__app.running && sapp_mouse_locked(); }
bool tri_keyboard_is_down(int keyCode) { return keyCode >= 0 && keyCode < 512 && tri__app.keyDown[keyCode]; }

void tri_window_add_event_listener(TriInputCallback callback, void* user) {
    if (tri__app.inputListenerCount >= TRI_MAX_INPUT_LISTENERS) {
        TRI_LOG_ERROR("tri_window_add_event_listener: too many listeners");
        return;
    }
    tri__app.inputListeners[tri__app.inputListenerCount].cb = callback;
    tri__app.inputListeners[tri__app.inputListenerCount].user = user;
    tri__app.inputListenerCount++;
}

void tri__app_run(const TriAppConfig* config, TriAppGfxInit init, TriAppFrame frame, TriAppShutdown shutdown) {
    if (tri__app.running) {
        TRI_LOG_WARN("the animation loop is already running");
        return;
    }
    tri__app.config = *config;
    snprintf(tri__app.title, sizeof(tri__app.title), "%s", config->title ? config->title : "trident");
    tri__app.init = init;
    tri__app.frame = frame;
    tri__app.shutdown = shutdown;

#if !defined(__EMSCRIPTEN__)
    const char* step = getenv("TRI_FIXED_TIMESTEP_MS");
    if (step) tri__app.fixedStepMs = atof(step);
    tri__app.screenshotPath = getenv("TRI_SCREENSHOT");
    const char* shotFrame = getenv("TRI_SCREENSHOT_FRAME");
    tri__app.screenshotFrame = shotFrame ? atoi(shotFrame) : 60;
    const char* maxFrames = getenv("TRI_MAX_FRAMES");
    if (maxFrames) tri__app.maxFrames = atoi(maxFrames);
#else
    tri__app.fixedStepMs = tri__js_query_number("fixedStep");
    tri__app.stopFrame = (int)tri__js_query_number("stopFrame");
#endif

    sapp_run(&(sapp_desc){
        .init_cb = tri__app_init_cb,
        .frame_cb = tri__app_frame_cb,
        .cleanup_cb = tri__app_cleanup_cb,
        .event_cb = tri__app_event_cb,
        .width = config->width,
        .height = config->height,
        .sample_count = config->sampleCount,
        .high_dpi = config->highDpi,
        .window_title = tri__app.title,
        .icon.sokol_default = true,
        .logger.func = slog_func,
        .html5 = {
            .canvas_selector = "#canvas",
            .preserve_drawing_buffer = true, /* lets screenshots / canvas.toDataURL see the frame */
        },
    });
}

/* -------------------------------------------------------------------------- */
/* window.* equivalents                                                        */
/* -------------------------------------------------------------------------- */

int tri_window_inner_width(void) {
#if defined(__EMSCRIPTEN__)
    return tri__js_inner_width();
#else
    if (tri__app.running) return (int)(sapp_widthf() / sapp_dpi_scale());
    return tri__app.config.width > 0 ? tri__app.config.width : 1280;
#endif
}

int tri_window_inner_height(void) {
#if defined(__EMSCRIPTEN__)
    return tri__js_inner_height();
#else
    if (tri__app.running) return (int)(sapp_heightf() / sapp_dpi_scale());
    return tri__app.config.height > 0 ? tri__app.config.height : 720;
#endif
}

float tri_window_device_pixel_ratio(void) {
#if defined(__EMSCRIPTEN__)
    return (float)tri__js_device_pixel_ratio();
#else
    return tri__app.running ? sapp_dpi_scale() : 1.0f;
#endif
}

void tri_window_add_resize_listener(TriEventCallback callback, void* user) {
    if (tri__app.resizeListenerCount >= TRI_MAX_RESIZE_LISTENERS) {
        TRI_LOG_ERROR("tri_window_add_resize_listener: too many listeners");
        return;
    }
    tri__app.resizeListeners[tri__app.resizeListenerCount].cb = callback;
    tri__app.resizeListeners[tri__app.resizeListenerCount].user = user;
    tri__app.resizeListenerCount++;
}

void tri_window_close(void) {
    if (tri__app.running) sapp_request_quit();
}
