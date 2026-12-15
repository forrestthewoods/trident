/* tri_controls.c -- OrbitControls (three.js examples/jsm/controls/OrbitControls.js,
   MIT License) and Stats.

   Ported from three.js r187 with the same state machine and math: left mouse
   rotates (ctrl/meta/shift + left pans), middle dollies, right pans, the wheel
   dollies, one finger rotates and two fingers dolly + pan. zoomToCursor and
   keyboard panning are not ported yet. */
#include "tri_internal.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

enum { TRI_ORBIT_NONE = -1, TRI_ORBIT_ROTATE, TRI_ORBIT_DOLLY, TRI_ORBIT_PAN, TRI_ORBIT_TOUCH_ROTATE, TRI_ORBIT_TOUCH_PAN,
       TRI_ORBIT_TOUCH_DOLLY_PAN, TRI_ORBIT_TOUCH_DOLLY_ROTATE };

#define TRI_ORBIT_EPS 0.000001f
#define TRI_TWO_PI (2 * TRI_PI)

typedef struct TriSpherical { float radius, phi, theta; } TriSpherical;

typedef struct TriOrbitControlsState {
    int           state;
    TriSpherical  spherical;
    TriSpherical  sphericalDelta;
    float         scale;
    TriVector3    panOffset;
    TriVector2    rotateStart, panStart, dollyStart;
    TriQuaternion quat, quatInverse;
    TriVector3    lastPosition, lastTargetPosition;
    TriQuaternion lastQuaternion;
    int           pointers[2];
    TriVector2    pointerPositions[2];
    int           pointerCount;
} TriOrbitControlsState;

static TriSpherical tri__spherical_from_vec3(TriVector3 v) {
    TriSpherical s;
    s.radius = tri_vec3_length(v);
    if (s.radius == 0) { s.theta = 0; s.phi = 0; }
    else {
        s.theta = atan2f(v.x, v.z);
        float c = v.y / s.radius;
        s.phi = acosf(c < -1 ? -1 : (c > 1 ? 1 : c));
    }
    return s;
}

static TriVector3 tri__vec3_from_spherical(TriSpherical s) {
    float sinPhiRadius = sinf(s.phi) * s.radius;
    return tri_vec3(sinPhiRadius * sinf(s.theta), cosf(s.phi) * s.radius, sinPhiRadius * cosf(s.theta));
}

static bool tri__is_perspective(const TriCamera* c) { return c->objectType == TRI_PERSPECTIVE_CAMERA; }
static bool tri__is_ortho(const TriCamera* c) { return c->objectType == TRI_ORTHOGRAPHIC_CAMERA; }

static void tri__orbit_rotate_left(TriOrbitControls* c, float angle) { c->_state->sphericalDelta.theta -= angle; }
static void tri__orbit_rotate_up(TriOrbitControls* c, float angle) { c->_state->sphericalDelta.phi -= angle; }

static float tri__orbit_zoom_scale(TriOrbitControls* c, float delta) {
    float normalizedDelta = fabsf(delta * 0.01f);
    return powf(0.95f, c->zoomSpeed * normalizedDelta);
}

static void tri__orbit_dolly_out(TriOrbitControls* c, float dollyScale) {
    if (tri__is_perspective(c->object) || tri__is_ortho(c->object)) c->_state->scale /= dollyScale;
}

static void tri__orbit_dolly_in(TriOrbitControls* c, float dollyScale) {
    if (tri__is_perspective(c->object) || tri__is_ortho(c->object)) c->_state->scale *= dollyScale;
}

static TriVector3 tri__matrix_column(const TriMatrix4* m, int col) {
    return tri_vec3(m->elements[col * 4], m->elements[col * 4 + 1], m->elements[col * 4 + 2]);
}

static void tri__orbit_pan_left(TriOrbitControls* c, float distance, const TriMatrix4* m) {
    TriVector3 v = tri_vec3_multiply_scalar(tri__matrix_column(m, 0), -distance);
    c->_state->panOffset = tri_vec3_add(c->_state->panOffset, v);
}

static void tri__orbit_pan_up(TriOrbitControls* c, float distance, const TriMatrix4* m) {
    TriVector3 v;
    if (c->screenSpacePanning) v = tri__matrix_column(m, 1);
    else v = tri_vec3_cross(c->object->up, tri__matrix_column(m, 0));
    c->_state->panOffset = tri_vec3_add(c->_state->panOffset, tri_vec3_multiply_scalar(v, distance));
}

static void tri__orbit_pan(TriOrbitControls* c, float deltaX, float deltaY) {
    float clientWidth = (float)tri_window_inner_width(), clientHeight = (float)tri_window_inner_height();
    if (tri__is_perspective(c->object)) {
        TriPerspectiveCamera* pc = (TriPerspectiveCamera*)c->object;
        float targetDistance = tri_vec3_length(tri_vec3_sub(pc->position, c->target));
        targetDistance *= tanf((pc->fov / 2) * TRI_PI / 180.0f);
        tri__orbit_pan_left(c, 2 * deltaX * targetDistance / clientHeight, &pc->matrix);
        tri__orbit_pan_up(c, 2 * deltaY * targetDistance / clientHeight, &pc->matrix);
    } else if (tri__is_ortho(c->object)) {
        TriOrthographicCamera* oc = (TriOrthographicCamera*)c->object;
        tri__orbit_pan_left(c, deltaX * (oc->right - oc->left) / oc->zoom / clientWidth, &oc->matrix);
        tri__orbit_pan_up(c, deltaY * (oc->top - oc->bottom) / oc->zoom / clientHeight, &oc->matrix);
    }
}

static float tri__orbit_clamp_distance(TriOrbitControls* c, float d) {
    return fmaxf(c->minDistance, fminf(c->maxDistance, d));
}

bool tri_orbit_controls_update(TriOrbitControls* c, float deltaTime) {
    TriOrbitControlsState* s = c->_state;
    TriCamera* object = c->object;
    TriVector3 v = tri_vec3_sub(object->position, c->target);
    v = tri_vec3_apply_quaternion(v, s->quat);
    s->spherical = tri__spherical_from_vec3(v);

    if (c->autoRotate && s->state == TRI_ORBIT_NONE) {
        float angle = deltaTime > 0 ? (TRI_TWO_PI / 60 * c->autoRotateSpeed) * deltaTime : TRI_TWO_PI / 60 / 60 * c->autoRotateSpeed;
        tri__orbit_rotate_left(c, angle);
    }
    if (c->enableDamping) {
        s->spherical.theta += s->sphericalDelta.theta * c->dampingFactor;
        s->spherical.phi += s->sphericalDelta.phi * c->dampingFactor;
    } else {
        s->spherical.theta += s->sphericalDelta.theta;
        s->spherical.phi += s->sphericalDelta.phi;
    }

    float mn = c->minAzimuthAngle, mx = c->maxAzimuthAngle;
    if (isfinite(mn) && isfinite(mx)) {
        if (mn < -TRI_PI) mn += TRI_TWO_PI; else if (mn > TRI_PI) mn -= TRI_TWO_PI;
        if (mx < -TRI_PI) mx += TRI_TWO_PI; else if (mx > TRI_PI) mx -= TRI_TWO_PI;
        if (mn <= mx) s->spherical.theta = fmaxf(mn, fminf(mx, s->spherical.theta));
        else s->spherical.theta = (s->spherical.theta > (mn + mx) / 2) ? fmaxf(mn, s->spherical.theta) : fminf(mx, s->spherical.theta);
    }
    s->spherical.phi = fmaxf(c->minPolarAngle, fminf(c->maxPolarAngle, s->spherical.phi));
    s->spherical.phi = fmaxf(TRI_ORBIT_EPS, fminf(TRI_PI - TRI_ORBIT_EPS, s->spherical.phi)); /* makeSafe */

    if (c->enableDamping) c->target = tri_vec3_add(c->target, tri_vec3_multiply_scalar(s->panOffset, c->dampingFactor));
    else c->target = tri_vec3_add(c->target, s->panOffset);

    bool zoomChanged = false;
    if (tri__is_ortho(object)) {
        s->spherical.radius = tri__orbit_clamp_distance(c, s->spherical.radius);
    } else {
        float prevRadius = s->spherical.radius;
        s->spherical.radius = tri__orbit_clamp_distance(c, s->spherical.radius * s->scale);
        zoomChanged = prevRadius != s->spherical.radius;
    }

    v = tri__vec3_from_spherical(s->spherical);
    v = tri_vec3_apply_quaternion(v, s->quatInverse);
    object->position = tri_vec3_add(c->target, v);
    tri_object3d_look_at(object, c->target.x, c->target.y, c->target.z);

    if (c->enableDamping) {
        s->sphericalDelta.theta *= (1 - c->dampingFactor);
        s->sphericalDelta.phi *= (1 - c->dampingFactor);
        s->panOffset = tri_vec3_multiply_scalar(s->panOffset, 1 - c->dampingFactor);
    } else {
        s->sphericalDelta.theta = s->sphericalDelta.phi = 0;
        s->panOffset = tri_vec3(0, 0, 0);
    }

    if (tri__is_ortho(object)) {
        TriOrthographicCamera* oc = (TriOrthographicCamera*)object;
        float prevZoom = oc->zoom;
        oc->zoom = fmaxf(c->minZoom, fminf(c->maxZoom, oc->zoom / s->scale));
        if (prevZoom != oc->zoom) {
            tri_camera_update_projection_matrix(oc);
            zoomChanged = true;
        }
    }
    s->scale = 1;

    TriVector3 dp = tri_vec3_sub(s->lastPosition, object->position);
    TriVector3 dt = tri_vec3_sub(s->lastTargetPosition, c->target);
    if (zoomChanged || tri_vec3_dot(dp, dp) > TRI_ORBIT_EPS ||
        8 * (1 - tri_quat_dot(s->lastQuaternion, object->quaternion)) > TRI_ORBIT_EPS ||
        tri_vec3_dot(dt, dt) > TRI_ORBIT_EPS) {
        s->lastPosition = object->position;
        s->lastQuaternion = object->quaternion;
        s->lastTargetPosition = c->target;
        return true;
    }
    return false;
}

/* ---- pointer handling -------------------------------------------------------- */

static int tri__orbit_pointer_index(TriOrbitControlsState* s, int id) {
    for (int i = 0; i < s->pointerCount; i++) if (s->pointers[i] == id) return i;
    return -1;
}

static TriVector2 tri__orbit_other_pointer(TriOrbitControlsState* s, int id) {
    return s->pointerPositions[s->pointers[0] == id ? 1 : 0];
}

static void tri__orbit_touch_start(TriOrbitControls* c) {
    TriOrbitControlsState* s = c->_state;
    if (s->pointerCount == 1) {
        if (!c->enableRotate) { s->state = TRI_ORBIT_NONE; return; }
        s->rotateStart = s->pointerPositions[0];
        s->state = TRI_ORBIT_TOUCH_ROTATE;
    } else if (s->pointerCount == 2) {
        if (!c->enableZoom && !c->enablePan) { s->state = TRI_ORBIT_NONE; return; }
        TriVector2 a = s->pointerPositions[0], b = s->pointerPositions[1];
        float dx = a.x - b.x, dy = a.y - b.y;
        if (c->enableZoom) s->dollyStart = tri_vec2(0, sqrtf(dx * dx + dy * dy));
        if (c->enablePan) s->panStart = tri_vec2(0.5f * (a.x + b.x), 0.5f * (a.y + b.y));
        s->state = TRI_ORBIT_TOUCH_DOLLY_PAN;
    }
}

static void tri__orbit_event(const TriEvent* e, void* user) {
    TriOrbitControls* c = (TriOrbitControls*)user;
    TriOrbitControlsState* s = c->_state;
    if (!c->enabled) return;
    float clientHeight = (float)tri_window_inner_height();
    bool isTouch = e->pointerId > 0;

    switch (e->type) {
    case TRI_EVENT_POINTER_DOWN: {
        if (s->pointerCount < 2 && tri__orbit_pointer_index(s, e->pointerId) < 0) {
            s->pointers[s->pointerCount] = e->pointerId;
            s->pointerPositions[s->pointerCount] = tri_vec2(e->clientX, e->clientY);
            s->pointerCount++;
        }
        if (isTouch) { tri__orbit_touch_start(c); break; }
        int action;
        if (e->button == 0) action = (e->ctrlKey || e->metaKey || e->shiftKey) ? TRI_ORBIT_PAN : TRI_ORBIT_ROTATE;
        else if (e->button == 1) action = TRI_ORBIT_DOLLY;
        else action = TRI_ORBIT_PAN;
        if (action == TRI_ORBIT_PAN && e->button == 0 && !c->enablePan) action = TRI_ORBIT_NONE;
        if (action == TRI_ORBIT_ROTATE && !c->enableRotate) action = TRI_ORBIT_NONE;
        if (action == TRI_ORBIT_DOLLY && !c->enableZoom) action = TRI_ORBIT_NONE;
        if (action == TRI_ORBIT_PAN && !c->enablePan) action = TRI_ORBIT_NONE;
        if (action == TRI_ORBIT_ROTATE) s->rotateStart = tri_vec2(e->clientX, e->clientY);
        if (action == TRI_ORBIT_DOLLY) s->dollyStart = tri_vec2(e->clientX, e->clientY);
        if (action == TRI_ORBIT_PAN) s->panStart = tri_vec2(e->clientX, e->clientY);
        s->state = action;
        break;
    }
    case TRI_EVENT_POINTER_MOVE: {
        int idx = tri__orbit_pointer_index(s, e->pointerId);
        if (idx < 0) break;
        s->pointerPositions[idx] = tri_vec2(e->clientX, e->clientY);
        if (s->state == TRI_ORBIT_ROTATE || s->state == TRI_ORBIT_TOUCH_ROTATE) {
            TriVector2 end = tri_vec2(e->clientX, e->clientY);
            float dx = (end.x - s->rotateStart.x) * c->rotateSpeed, dy = (end.y - s->rotateStart.y) * c->rotateSpeed;
            tri__orbit_rotate_left(c, TRI_TWO_PI * dx / clientHeight); /* yes, height */
            tri__orbit_rotate_up(c, TRI_TWO_PI * dy / clientHeight);
            s->rotateStart = end;
            tri_orbit_controls_update(c, 0);
        } else if (s->state == TRI_ORBIT_DOLLY) {
            float dy = e->clientY - s->dollyStart.y;
            if (dy > 0) tri__orbit_dolly_out(c, tri__orbit_zoom_scale(c, dy));
            else if (dy < 0) tri__orbit_dolly_in(c, tri__orbit_zoom_scale(c, dy));
            s->dollyStart = tri_vec2(e->clientX, e->clientY);
            tri_orbit_controls_update(c, 0);
        } else if (s->state == TRI_ORBIT_PAN) {
            TriVector2 end = tri_vec2(e->clientX, e->clientY);
            tri__orbit_pan(c, (end.x - s->panStart.x) * c->panSpeed, (end.y - s->panStart.y) * c->panSpeed);
            s->panStart = end;
            tri_orbit_controls_update(c, 0);
        } else if (s->state == TRI_ORBIT_TOUCH_DOLLY_PAN && s->pointerCount == 2) {
            TriVector2 a = tri_vec2(e->clientX, e->clientY), b = tri__orbit_other_pointer(s, e->pointerId);
            if (c->enableZoom) {
                float dx = a.x - b.x, dy = a.y - b.y;
                float distance = sqrtf(dx * dx + dy * dy);
                float ratio = powf(distance / fmaxf(s->dollyStart.y, 1e-6f), c->zoomSpeed);
                tri__orbit_dolly_out(c, ratio);
                s->dollyStart.y = distance;
            }
            if (c->enablePan) {
                TriVector2 mid = tri_vec2(0.5f * (a.x + b.x), 0.5f * (a.y + b.y));
                tri__orbit_pan(c, (mid.x - s->panStart.x) * c->panSpeed, (mid.y - s->panStart.y) * c->panSpeed);
                s->panStart = mid;
            }
            tri_orbit_controls_update(c, 0);
        }
        break;
    }
    case TRI_EVENT_POINTER_UP: {
        int idx = tri__orbit_pointer_index(s, e->pointerId);
        if (idx >= 0) {
            for (int i = idx; i < s->pointerCount - 1; i++) {
                s->pointers[i] = s->pointers[i + 1];
                s->pointerPositions[i] = s->pointerPositions[i + 1];
            }
            s->pointerCount--;
        }
        if (s->pointerCount == 0) s->state = TRI_ORBIT_NONE;
        else if (isTouch) tri__orbit_touch_start(c);
        break;
    }
    case TRI_EVENT_WHEEL:
        if (!c->enableZoom || s->state != TRI_ORBIT_NONE) break;
        if (e->deltaY < 0) tri__orbit_dolly_in(c, tri__orbit_zoom_scale(c, e->deltaY));
        else if (e->deltaY > 0) tri__orbit_dolly_out(c, tri__orbit_zoom_scale(c, e->deltaY));
        tri_orbit_controls_update(c, 0);
        break;
    default:
        break;
    }
}

TriOrbitControls* tri_orbit_controls_new(void* camera) {
    TriObject3D* o = tri__as_object3d(camera, "tri_orbit_controls_new");
    if (!o || !tri__is_camera(o)) {
        TRI_LOG_ERROR("tri_orbit_controls_new: argument is not a camera");
        return NULL;
    }
    TriOrbitControls* c = (TriOrbitControls*)tri__alloc(sizeof(TriOrbitControls));
    TriOrbitControlsState* s = (TriOrbitControlsState*)tri__alloc(sizeof(TriOrbitControlsState));
    c->_state = s;
    c->object = (TriCamera*)o;
    c->target = tri_vec3(0, 0, 0);
    c->enabled = true;
    c->minDistance = 0;
    c->maxDistance = INFINITY;
    c->minZoom = 0;
    c->maxZoom = INFINITY;
    c->minPolarAngle = 0;
    c->maxPolarAngle = TRI_PI;
    c->minAzimuthAngle = -INFINITY;
    c->maxAzimuthAngle = INFINITY;
    c->enableDamping = false;
    c->dampingFactor = 0.05f;
    c->enableZoom = true;
    c->zoomSpeed = 1;
    c->enableRotate = true;
    c->rotateSpeed = 1;
    c->enablePan = true;
    c->panSpeed = 1;
    c->screenSpacePanning = true;
    c->autoRotate = false;
    c->autoRotateSpeed = 2;
    s->state = TRI_ORBIT_NONE;
    s->scale = 1;
    s->quat = tri_quat_set_from_unit_vectors(o->up, tri_vec3(0, 1, 0));
    s->quatInverse = tri_quat_invert(s->quat);
    s->lastQuaternion = tri_quat_identity();
    tri_window_add_event_listener(tri__orbit_event, c);
    tri_orbit_controls_update(c, 0); /* three.js calls update() in the constructor */
    return c;
}

void tri_orbit_controls_dispose(TriOrbitControls* c) {
    if (!c) return;
    c->enabled = false; /* the listener stays registered but ignores events */
    /* the struct is kept alive because the window still holds the listener */
}

/* -------------------------------------------------------------------------- */
/* PointerLockControls (three.js examples/jsm/controls/PointerLockControls.js, MIT) */
/* -------------------------------------------------------------------------- */

#define TRI_PLC_MOUSE_SENSITIVITY 0.002f

static void tri__plc_event(const TriEvent* e, void* user) {
    TriPointerLockControls* c = (TriPointerLockControls*)user;
    if (e->type == TRI_EVENT_POINTER_LOCK_CHANGE) {
        /* onPointerlockChange (the listener stays connected after dispose, like the orbit controls) */
        if (!c->object) return;
        if (tri_document_pointer_locked()) {
            if (c->onLock) c->onLock(c, c->user);
            c->isLocked = true;
        } else {
            if (c->onUnlock) c->onUnlock(c, c->user);
            c->isLocked = false;
        }
        return;
    }
    if (e->type != TRI_EVENT_POINTER_MOVE || !c->object) return;
    /* onMouseMove */
    if (c->enabled == false || c->isLocked == false) return;
    TriObject3D* camera = (TriObject3D*)c->object;
    tri__sync_rotation(camera);
    TriEuler euler = tri_euler_set_from_quaternion(camera->quaternion, TRI_EULER_YXZ);
    euler.y -= e->movementX * TRI_PLC_MOUSE_SENSITIVITY * c->pointerSpeed;
    euler.x -= e->movementY * TRI_PLC_MOUSE_SENSITIVITY * c->pointerSpeed;
    euler.x = fmaxf(TRI_PI / 2 - c->maxPolarAngle, fminf(TRI_PI / 2 - c->minPolarAngle, euler.x));
    camera->quaternion = tri_quat_set_from_euler(euler);
    tri__sync_rotation(camera);
    if (c->onChange) c->onChange(c, c->user);
}

TriPointerLockControls* tri_pointer_lock_controls_new(void* cameraArg) {
    TriObject3D* o = tri__as_object3d(cameraArg, "tri_pointer_lock_controls_new");
    if (!o) return NULL;
    TriPointerLockControls* c = (TriPointerLockControls*)tri__alloc(sizeof(TriPointerLockControls));
    c->object = (TriCamera*)o;
    c->enabled = true;
    c->isLocked = false;
    c->minPolarAngle = 0;
    c->maxPolarAngle = TRI_PI;
    c->pointerSpeed = 1.0f;
    tri_window_add_event_listener(tri__plc_event, c);
    return c;
}

TriVector3 tri_pointer_lock_controls_get_direction(const TriPointerLockControls* c) {
    TriObject3D* camera = (TriObject3D*)c->object;
    tri__sync_rotation(camera);
    return tri_vec3_apply_quaternion(tri_vec3(0, 0, -1), camera->quaternion);
}

static TriVector3 tri__mat4_column(const TriMatrix4* m, int i) {
    return tri_vec3(m->elements[i * 4], m->elements[i * 4 + 1], m->elements[i * 4 + 2]);
}

void tri_pointer_lock_controls_move_forward(TriPointerLockControls* c, float distance) {
    if (c->enabled == false) return;
    /* move forward parallel to the xz-plane; assumes camera.up is y-up */
    TriObject3D* camera = (TriObject3D*)c->object;
    TriVector3 v = tri__mat4_column(&camera->matrix, 0);
    v = tri_vec3_cross(camera->up, v);
    camera->position = tri_vec3_add(camera->position, tri_vec3_multiply_scalar(v, distance));
}

void tri_pointer_lock_controls_move_right(TriPointerLockControls* c, float distance) {
    if (c->enabled == false) return;
    TriObject3D* camera = (TriObject3D*)c->object;
    TriVector3 v = tri__mat4_column(&camera->matrix, 0);
    camera->position = tri_vec3_add(camera->position, tri_vec3_multiply_scalar(v, distance));
}

void tri_pointer_lock_controls_lock(TriPointerLockControls* c) { (void)c; tri_document_request_pointer_lock(); }
void tri_pointer_lock_controls_unlock(TriPointerLockControls* c) { (void)c; tri_document_exit_pointer_lock(); }

void tri_pointer_lock_controls_dispose(TriPointerLockControls* c) {
    if (!c) return;
    c->enabled = false;   /* the window keeps the listener; the struct stays alive */
    c->onLock = c->onUnlock = c->onChange = NULL;
}

/* -------------------------------------------------------------------------- */
/* Stats                                                                       */
/* -------------------------------------------------------------------------- */

struct TriStats {
    double beginTime, prevTime;
    int    frames;
    float  fps, ms;
};

#if defined(__EMSCRIPTEN__)
EM_JS(void, tri__stats_create_dom, (void), {
    if (document.getElementById('tri-stats')) return;
    var d = document.createElement('div');
    d.id = 'tri-stats';
    d.style.cssText = 'position:fixed;top:0;left:0;z-index:10000;padding:3px 6px;font:bold 11px Helvetica,Arial,sans-serif;' +
                      'color:#0ff;background:#002;opacity:0.9;pointer-events:none;';
    d.textContent = '-- FPS';
    document.body.appendChild(d);
});
EM_JS(void, tri__stats_set_dom, (double fps, double ms), {
    var d = document.getElementById('tri-stats');
    if (d) d.textContent = Math.round(fps) + ' FPS (' + ms.toFixed(1) + ' ms)';
});
#endif

TriStats* tri_stats_new(void) {
    TriStats* s = (TriStats*)tri__alloc(sizeof(TriStats));
    s->beginTime = s->prevTime = tri__now_ms();
#if defined(__EMSCRIPTEN__)
    tri__stats_create_dom();
#endif
    return s;
}

void tri_stats_update(TriStats* s) {
    if (!s) return;
    double time = tri__now_ms();
    s->ms = (float)(time - s->beginTime);
    s->beginTime = time;
    s->frames++;
    if (time >= s->prevTime + 1000) {
        s->fps = (float)(s->frames * 1000 / (time - s->prevTime));
        s->prevTime = time;
        s->frames = 0;
#if defined(__EMSCRIPTEN__)
        tri__stats_set_dom(s->fps, s->ms);
#else
        tri__app_show_stats(s->fps, s->ms);
#endif
    }
}
