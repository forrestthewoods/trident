/* tri_animation.c -- the three.js animation system: KeyframeTrack, AnimationClip,
   interpolants, PropertyBinding, PropertyMixer, AnimationMixer and AnimationAction.
   Ported from three.js (MIT License, Copyright 2010-2026 three.js authors):
   the files in src/animation and src/math/interpolants, plus GLTFLoader's cubic spline
   interpolant. Times and blend weights are doubles, like JavaScript numbers; keyframe data is
   float32 like three.js's Float32Arrays, so results match three.js closely. */
#include "tri_internal.h"
#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* KeyframeTrack / AnimationClip                                              */
/* ------------------------------------------------------------------------- */

static TriKeyframeTrack* tri__track_new(TriKeyframeTrackType type, const char* name, const float* times, int timeCount,
                                        const float* values, int valueCount, TriInterpolation interpolation) {
    if (timeCount <= 0 || valueCount <= 0 || !times || !values || valueCount % timeCount != 0) {
        TRI_LOG_ERROR("KeyframeTrack '%s': needs times and a whole number of values per time", name ? name : "");
        return NULL;
    }
    TriKeyframeTrack* t = (TriKeyframeTrack*)tri__alloc(sizeof(TriKeyframeTrack));
    snprintf(t->name, sizeof(t->name), "%s", name ? name : "");
    t->trackType = type;
    t->times = (float*)tri__alloc(sizeof(float) * (size_t)timeCount);
    t->values = (float*)tri__alloc(sizeof(float) * (size_t)valueCount);
    memcpy(t->times, times, sizeof(float) * (size_t)timeCount);
    memcpy(t->values, values, sizeof(float) * (size_t)valueCount);
    t->timeCount = timeCount;
    t->valueCount = valueCount;
    if (interpolation == 0) interpolation = TRI_INTERPOLATE_LINEAR;
    if (interpolation == TRI_INTERPOLATE_SMOOTH) {
        TRI_LOG_WARN_ONCE("KeyframeTrack: InterpolateSmooth is not supported yet, using linear");
        interpolation = TRI_INTERPOLATE_LINEAR;
    }
    t->interpolation = interpolation;
    return t;
}

TriKeyframeTrack* tri_number_keyframe_track_new(const char* name, const float* times, int timeCount, const float* values, int valueCount, TriInterpolation interpolation) {
    return tri__track_new(TRI_NUMBER_KEYFRAME_TRACK, name, times, timeCount, values, valueCount, interpolation);
}
TriKeyframeTrack* tri_vector_keyframe_track_new(const char* name, const float* times, int timeCount, const float* values, int valueCount, TriInterpolation interpolation) {
    return tri__track_new(TRI_VECTOR_KEYFRAME_TRACK, name, times, timeCount, values, valueCount, interpolation);
}
TriKeyframeTrack* tri_quaternion_keyframe_track_new(const char* name, const float* times, int timeCount, const float* values, int valueCount, TriInterpolation interpolation) {
    return tri__track_new(TRI_QUATERNION_KEYFRAME_TRACK, name, times, timeCount, values, valueCount, interpolation);
}

int tri_keyframe_track_get_value_size(const TriKeyframeTrack* track) { return track->valueCount / track->timeCount; }

void tri_keyframe_track_free(TriKeyframeTrack* track) {
    if (!track) return;
    tri__free(track->times);
    tri__free(track->values);
    tri__free(track);
}

/* KeyframeTrack.optimize(): removes keyframes that equal both neighbours */
TriKeyframeTrack* tri_keyframe_track_optimize(TriKeyframeTrack* track) {
    float* times = track->times;
    float* values = track->values;
    int stride = tri_keyframe_track_get_value_size(track);
    int lastIndex = track->timeCount - 1;
    int writeIndex = 1;
    for (int i = 1; i < lastIndex; i++) {
        bool keep = false;
        float time = times[i], timeNext = times[i + 1];
        if (time != timeNext && (i != 1 || time != times[0])) {
            int offset = i * stride, offsetP = offset - stride, offsetN = offset + stride;
            for (int j = 0; j != stride; j++) {
                float value = values[offset + j];
                if (value != values[offsetP + j] || value != values[offsetN + j]) {
                    keep = true;
                    break;
                }
            }
        }
        if (keep) {
            if (i != writeIndex) {
                times[writeIndex] = times[i];
                memmove(values + writeIndex * stride, values + i * stride, sizeof(float) * (size_t)stride);
            }
            writeIndex++;
        }
    }
    if (lastIndex > 0) {
        times[writeIndex] = times[lastIndex];
        memmove(values + writeIndex * stride, values + lastIndex * stride, sizeof(float) * (size_t)stride);
        writeIndex++;
    }
    track->timeCount = writeIndex;
    track->valueCount = writeIndex * stride;
    return track;
}

TriAnimationClip* tri_animation_clip_optimize(TriAnimationClip* clip) {
    for (int i = 0; i < clip->trackCount; i++) tri_keyframe_track_optimize(clip->tracks[i]);
    return clip;
}

TriAnimationClip* tri_animation_clip_new(const char* name, double duration, TriKeyframeTrack* const* tracks, int trackCount) {
    TriAnimationClip* c = (TriAnimationClip*)tri__alloc(sizeof(TriAnimationClip));
    snprintf(c->name, sizeof(c->name), "%s", name ? name : "");
    c->id = tri__next_id();
    c->blendMode = TRI_NORMAL_ANIMATION_BLEND_MODE;
    c->tracks = (TriKeyframeTrack**)tri__alloc(sizeof(TriKeyframeTrack*) * (size_t)(trackCount + 1));
    for (int i = 0; i < trackCount; i++)
        if (tracks[i]) c->tracks[c->trackCount++] = tracks[i];
    if (duration < 0) {
        /* resetDuration() */
        duration = 0;
        for (int i = 0; i < c->trackCount; i++) {
            double d = c->tracks[i]->times[c->tracks[i]->timeCount - 1];
            if (d > duration) duration = d;
        }
    }
    c->duration = duration;
    return c;
}

TriAnimationClip* tri_animation_clip_find_by_name(TriAnimationClip* const* clips, int count, const char* name) {
    for (int i = 0; i < count; i++)
        if (clips[i] && strcmp(clips[i]->name, name) == 0) return clips[i];
    return NULL;
}

void tri_animation_clip_free(TriAnimationClip* clip) {
    if (!clip) return;
    for (int i = 0; i < clip->trackCount; i++) tri_keyframe_track_free(clip->tracks[i]);
    tri__free(clip->tracks);
    tri__free(clip);
}

/* ------------------------------------------------------------------------- */
/* Interpolants                                                               */
/* ------------------------------------------------------------------------- */

enum { TRI_INTERP_DISCRETE, TRI_INTERP_LINEAR, TRI_INTERP_QUATERNION, TRI_INTERP_CUBIC, TRI_INTERP_CUBIC_QUATERNION };

typedef struct TriInterpolant {
    int          kind;
    const float* times;
    int          timeCount;
    const float* values;
    int          valueSize;   /* sample size */
    double*      result;      /* the property mixer's buffer (first valueSize entries) */
    int          cacheIndex;  /* control interpolants */
} TriInterpolant;

/* Quaternion.slerpFlat */
static void tri__slerp_flat(double* dst, int dstOffset, const double* s0, int o0, const double* s1, int o1, double t) {
    double x0 = s0[o0], y0 = s0[o0 + 1], z0 = s0[o0 + 2], w0 = s0[o0 + 3];
    double x1 = s1[o1], y1 = s1[o1 + 1], z1 = s1[o1 + 2], w1 = s1[o1 + 3];
    if (w0 != w1 || x0 != x1 || y0 != y1 || z0 != z1) {
        double dot = x0 * x1 + y0 * y1 + z0 * z1 + w0 * w1;
        if (dot < 0) {
            x1 = -x1; y1 = -y1; z1 = -z1; w1 = -w1;
            dot = -dot;
        }
        double s = 1 - t;
        if (dot < 0.9995) {
            double theta = acos(dot);
            double sn = sin(theta);
            s = sin(s * theta) / sn;
            t = sin(t * theta) / sn;
            x0 = x0 * s + x1 * t; y0 = y0 * s + y1 * t; z0 = z0 * s + z1 * t; w0 = w0 * s + w1 * t;
        } else {
            x0 = x0 * s + x1 * t; y0 = y0 * s + y1 * t; z0 = z0 * s + z1 * t; w0 = w0 * s + w1 * t;
            double f = 1 / sqrt(x0 * x0 + y0 * y0 + z0 * z0 + w0 * w0);
            x0 *= f; y0 *= f; z0 *= f; w0 *= f;
        }
    }
    dst[dstOffset] = x0; dst[dstOffset + 1] = y0; dst[dstOffset + 2] = z0; dst[dstOffset + 3] = w0;
}

static void tri__interp_copy(TriInterpolant* ip, int index) {
    int stride = ip->valueSize;
    int offset = (ip->kind == TRI_INTERP_CUBIC || ip->kind == TRI_INTERP_CUBIC_QUATERNION) ? index * stride * 3 + stride : index * stride;
    for (int i = 0; i < stride; i++) ip->result[i] = ip->values[offset + i];
}

static void tri__interp_interpolate(TriInterpolant* ip, int i1, double t0, double t, double t1) {
    double* result = ip->result;
    const float* values = ip->values;
    int stride = ip->valueSize;
    switch (ip->kind) {
    case TRI_INTERP_DISCRETE:
        tri__interp_copy(ip, i1 - 1);
        break;
    case TRI_INTERP_LINEAR: {
        int offset1 = i1 * stride, offset0 = offset1 - stride;
        double weight1 = (t - t0) / (t1 - t0), weight0 = 1 - weight1;
        for (int i = 0; i < stride; i++) result[i] = values[offset0 + i] * weight0 + values[offset1 + i] * weight1;
        break;
    }
    case TRI_INTERP_QUATERNION: {
        double alpha = (t - t0) / (t1 - t0);
        double a[4], b[4];
        for (int offset = i1 * stride, end = offset + stride; offset != end; offset += 4) {
            for (int c = 0; c < 4; c++) { a[c] = values[offset - stride + c]; b[c] = values[offset + c]; }
            tri__slerp_flat(result, 0, a, 0, b, 0, alpha);
        }
        break;
    }
    case TRI_INTERP_CUBIC:
    case TRI_INTERP_CUBIC_QUATERNION: {
        int stride2 = stride * 2, stride3 = stride * 3;
        double td = t1 - t0;
        double p = (t - t0) / td, pp = p * p, ppp = pp * p;
        int offset1 = i1 * stride3, offset0 = offset1 - stride3;
        double s2 = -2 * ppp + 3 * pp, s3 = ppp - pp, s0 = 1 - s2, s1 = s3 - pp + p;
        for (int i = 0; i < stride; i++) {
            double p0 = values[offset0 + i + stride];
            double m0 = values[offset0 + i + stride2] * td;
            double p1 = values[offset1 + i + stride];
            double m1 = values[offset1 + i] * td;
            result[i] = s0 * p0 + s1 * m0 + s2 * p1 + s3 * m1;
        }
        if (ip->kind == TRI_INTERP_CUBIC_QUATERNION) {
            /* Quaternion.normalize() */
            double l = sqrt(result[0] * result[0] + result[1] * result[1] + result[2] * result[2] + result[3] * result[3]);
            if (l == 0) { result[0] = result[1] = result[2] = 0; result[3] = 1; }
            else { l = 1 / l; for (int c = 0; c < 4; c++) result[c] *= l; }
        }
        break;
    }
    }
}

/* Interpolant.evaluate: picks the interval with times[i1-1] <= t < times[i1] (three.js caches
   the last interval and scans; the interval it lands on is the same). */
static void tri__interp_evaluate(TriInterpolant* ip, double t) {
    const float* pp = ip->times;
    int n = ip->timeCount;
    if (!(t >= pp[0])) {
        if (t < pp[0]) { tri__interp_copy(ip, 0); return; }
    }
    if (!(t < pp[n - 1])) { tri__interp_copy(ip, n - 1); return; }
    int lo = 0, hi = n;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if (t < pp[mid]) hi = mid;
        else lo = mid + 1;
    }
    int i1 = lo;
    if (i1 == 0) { tri__interp_copy(ip, 0); return; }
    tri__interp_interpolate(ip, i1, pp[i1 - 1], t, pp[i1]);
}

/* control interpolants: LinearInterpolant(Float32Array(2), Float32Array(2), 1, Float32Array(1)) */
typedef struct TriControlInterpolant {
    float  times[2];
    float  values[2];
    float  result;
    int    cacheIndex;
} TriControlInterpolant;

static float tri__control_evaluate(TriControlInterpolant* ci, double t) {
    if (t < ci->times[0]) { ci->result = ci->values[0]; return ci->result; }
    if (!(t < ci->times[1])) { ci->result = ci->values[1]; return ci->result; }
    double t0 = ci->times[0], t1 = ci->times[1];
    double weight1 = (t - t0) / (t1 - t0), weight0 = 1 - weight1;
    ci->result = (float)(ci->values[0] * weight0 + ci->values[1] * weight1);
    return ci->result;
}

/* ------------------------------------------------------------------------- */
/* PropertyBinding / PropertyMixer                                            */
/* ------------------------------------------------------------------------- */

enum { TRI_PROP_NONE, TRI_PROP_POSITION, TRI_PROP_QUATERNION, TRI_PROP_SCALE };

typedef struct TriPropertyMixer {
    TriObject3D* root;
    char         trackName[128];
    TriObject3D* node;
    int          property;
    bool         quaternion;      /* typeName 'quaternion': slerp */
    int          valueSize;
    double*      buffer;          /* valueSize * 6 (quaternion) or * 5 */
    double       cumulativeWeight, cumulativeWeightAdditive;
    int          useCount, referenceCount, cacheIndex;
} TriPropertyMixer;

void tri_property_binding_sanitize_node_name(char* name) {
    char* w = name;
    for (char* r = name; *r; r++) {
        char c = *r;
        if (c == '[' || c == ']' || c == '.' || c == ':' || c == '/') continue;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') c = '_';
        *w++ = c;
    }
    *w = 0;
}

static TriObject3D* tri__search_subtree(TriObject3D* o, const char* name) {
    for (int i = 0; i < o->childrenCount; i++) {
        TriObject3D* c = o->children[i];
        if (strcmp(c->name, name) == 0) return c;
        TriObject3D* r = tri__search_subtree(c, name);
        if (r) return r;
    }
    return NULL;
}

/* PropertyBinding.findNode */
static TriObject3D* tri__find_node(TriObject3D* root, const char* nodeName) {
    if (!nodeName[0] || strcmp(nodeName, ".") == 0 || strcmp(nodeName, root->name) == 0) return root;
    if (root->objectType == TRI_SKINNED_MESH && ((TriSkinnedMesh*)root)->skeleton) {
        TriBone* bone = tri_skeleton_get_bone_by_name(((TriSkinnedMesh*)root)->skeleton, nodeName);
        if (bone) return (TriObject3D*)bone;
    }
    return tri__search_subtree(root, nodeName);
}

static void tri__binding_get(TriPropertyMixer* pm, double* buffer, int offset) {
    TriObject3D* n = pm->node;
    if (!n) return;
    switch (pm->property) {
    case TRI_PROP_POSITION: buffer[offset] = n->position.x; buffer[offset + 1] = n->position.y; buffer[offset + 2] = n->position.z; break;
    case TRI_PROP_SCALE: buffer[offset] = n->scale.x; buffer[offset + 1] = n->scale.y; buffer[offset + 2] = n->scale.z; break;
    case TRI_PROP_QUATERNION:
        tri__sync_rotation(n);
        buffer[offset] = n->quaternion.x; buffer[offset + 1] = n->quaternion.y;
        buffer[offset + 2] = n->quaternion.z; buffer[offset + 3] = n->quaternion.w;
        break;
    }
}

static void tri__binding_set(TriPropertyMixer* pm, const double* buffer, int offset) {
    TriObject3D* n = pm->node;
    if (!n) return;
    switch (pm->property) {
    case TRI_PROP_POSITION: n->position = tri_vec3((float)buffer[offset], (float)buffer[offset + 1], (float)buffer[offset + 2]); break;
    case TRI_PROP_SCALE: n->scale = tri_vec3((float)buffer[offset], (float)buffer[offset + 1], (float)buffer[offset + 2]); break;
    case TRI_PROP_QUATERNION: {
        /* quaternion.fromArray() fires onChange, which updates rotation */
        TriQuaternion q = { (float)buffer[offset], (float)buffer[offset + 1], (float)buffer[offset + 2], (float)buffer[offset + 3] };
        n->quaternion = q;
        n->rotation = tri_euler_set_from_quaternion(q, n->rotation.order);
        n->_syncedRotation = n->rotation;
        n->_syncedQuaternion = n->quaternion;
        break;
    }
    default: return;
    }
    n->matrixWorldNeedsUpdate = true;
}

static TriPropertyMixer* tri__property_mixer_new(TriObject3D* root, const TriKeyframeTrack* track) {
    TriPropertyMixer* pm = (TriPropertyMixer*)tri__alloc(sizeof(TriPropertyMixer));
    pm->root = root;
    snprintf(pm->trackName, sizeof(pm->trackName), "%s", track->name);
    pm->valueSize = tri_keyframe_track_get_value_size(track);
    pm->quaternion = track->trackType == TRI_QUATERNION_KEYFRAME_TRACK;
    pm->buffer = (double*)tri__alloc(sizeof(double) * (size_t)pm->valueSize * (pm->quaternion ? 6 : 5));
    pm->cacheIndex = -1;
    /* PropertyBinding.parseTrackName: "nodeName.property" */
    char nodeName[128];
    snprintf(nodeName, sizeof(nodeName), "%s", track->name);
    char* dot = strrchr(nodeName, '.');
    const char* prop = "";
    if (dot) { *dot = 0; prop = dot + 1; }
    else { prop = nodeName; nodeName[0] = 0; }
    if (strcmp(prop, "position") == 0) pm->property = TRI_PROP_POSITION;
    else if (strcmp(prop, "quaternion") == 0) pm->property = TRI_PROP_QUATERNION;
    else if (strcmp(prop, "scale") == 0) pm->property = TRI_PROP_SCALE;
    else TRI_LOG_WARN("PropertyBinding: property '%s' of track '%s' is not supported yet", prop, track->name);
    pm->node = tri__find_node(root, dot ? nodeName : "");
    if (!pm->node) TRI_LOG_WARN("PropertyBinding: no target node found for track: %s", track->name);
    return pm;
}

static void tri__mix(TriPropertyMixer* pm, int dst, int src, double t) {
    double* b = pm->buffer;
    if (pm->quaternion) {
        tri__slerp_flat(b, dst, b, dst, b, src, t);
    } else {
        double s = 1 - t;
        for (int i = 0; i < pm->valueSize; i++) b[dst + i] = b[dst + i] * s + b[src + i] * t;
    }
}

static void tri__mix_additive(TriPropertyMixer* pm, int dst, int src, double t) {
    double* b = pm->buffer;
    int stride = pm->valueSize;
    if (pm->quaternion) {
        /* Quaternion.multiplyQuaternionsFlat into the work slot, then slerp */
        int work = 5 * stride;
        double x0 = b[dst], y0 = b[dst + 1], z0 = b[dst + 2], w0 = b[dst + 3];
        double x1 = b[src], y1 = b[src + 1], z1 = b[src + 2], w1 = b[src + 3];
        b[work] = x0 * w1 + w0 * x1 + y0 * z1 - z0 * y1;
        b[work + 1] = y0 * w1 + w0 * y1 + z0 * x1 - x0 * z1;
        b[work + 2] = z0 * w1 + w0 * z1 + x0 * y1 - y0 * x1;
        b[work + 3] = w0 * w1 - x0 * x1 - y0 * y1 - z0 * z1;
        tri__slerp_flat(b, dst, b, dst, b, work, t);
    } else {
        for (int i = 0; i < stride; i++) b[dst + i] = b[dst + i] + b[src + i] * t;
    }
}

static void tri__set_additive_identity(TriPropertyMixer* pm) {
    int start = 4 * pm->valueSize;
    for (int i = 0; i < pm->valueSize; i++) pm->buffer[start + i] = 0;
    if (pm->quaternion) pm->buffer[start + 3] = 1;
}

static void tri__pm_accumulate(TriPropertyMixer* pm, int accuIndex, double weight) {
    int stride = pm->valueSize, offset = accuIndex * stride + stride;
    double currentWeight = pm->cumulativeWeight;
    if (currentWeight == 0) {
        for (int i = 0; i < stride; i++) pm->buffer[offset + i] = pm->buffer[i];
        currentWeight = weight;
    } else {
        currentWeight += weight;
        double mix = weight / currentWeight;
        tri__mix(pm, offset, 0, mix);
    }
    pm->cumulativeWeight = currentWeight;
}

static void tri__pm_accumulate_additive(TriPropertyMixer* pm, double weight) {
    if (pm->cumulativeWeightAdditive == 0) tri__set_additive_identity(pm);
    tri__mix_additive(pm, 4 * pm->valueSize, 0, weight);
    pm->cumulativeWeightAdditive += weight;
}

static void tri__pm_apply(TriPropertyMixer* pm, int accuIndex) {
    int stride = pm->valueSize, offset = accuIndex * stride + stride;
    double weight = pm->cumulativeWeight, weightAdditive = pm->cumulativeWeightAdditive;
    pm->cumulativeWeight = 0;
    pm->cumulativeWeightAdditive = 0;
    if (weight < 1) tri__mix(pm, offset, stride * 3, 1 - weight);
    if (weightAdditive > 0) tri__mix_additive(pm, offset, 4 * stride, 1);
    for (int i = stride, e = stride + stride; i != e; i++) {
        if (pm->buffer[i] != pm->buffer[i + stride]) {
            tri__binding_set(pm, pm->buffer, offset);
            break;
        }
    }
}

static void tri__pm_save_original_state(TriPropertyMixer* pm) {
    int stride = pm->valueSize, orig = stride * 3;
    tri__binding_get(pm, pm->buffer, orig);
    for (int i = stride; i != orig; i++) pm->buffer[i] = pm->buffer[orig + (i % stride)];
    tri__set_additive_identity(pm);
    pm->cumulativeWeight = 0;
    pm->cumulativeWeightAdditive = 0;
}

static void tri__pm_restore_original_state(TriPropertyMixer* pm) {
    tri__binding_set(pm, pm->buffer, pm->valueSize * 3);
}

/* ------------------------------------------------------------------------- */
/* AnimationMixer / AnimationAction                                           */
/* ------------------------------------------------------------------------- */

typedef struct TriAnimationActionState {
    TriAnimationMixer*      mixer;
    TriAnimationClip*       clip;
    TriObject3D*            localRoot;
    TriInterpolant*         interpolants;
    TriPropertyMixer**      propertyBindings;
    int                     cacheIndex;       /* -1 = null */
    TriControlInterpolant*  timeScaleInterpolant;
    TriControlInterpolant*  weightInterpolant;
    bool                    hasRestoreTimeScale;
    double                  restoreTimeScale;
    int                     loopCount;
    bool                    hasStartTime;
    double                  startTime;
    double                  effectiveTimeScale;
    double                  effectiveWeight;
} TriAnimationActionState;

typedef struct TriMixerListener {
    char                type[16];
    TriAnimationEventFn fn;
    void*               user;
} TriMixerListener;

typedef struct TriAnimationMixerState {
    TriObject3D*            root;
    int                     accuIndex;
    TriAnimationAction**    actions;  int actionCount, actionCap, nActiveActions;
    TriPropertyMixer**      bindings; int bindingCount, bindingCap, nActiveBindings;
    TriControlInterpolant** controls; int controlCount, controlCap, nActiveControls;
    TriMixerListener*       listeners; int listenerCount, listenerCap;
} TriAnimationMixerState;

#define TRI_GROW(arr, count, cap, type)                                       \
    do {                                                                      \
        if ((count) == (cap)) {                                               \
            int ncap_ = (cap) ? (cap) * 2 : 16;                               \
            type* n_ = (type*)tri__alloc(sizeof(type) * (size_t)ncap_);       \
            if (arr) memcpy(n_, arr, sizeof(type) * (size_t)(count));         \
            tri__free(arr);                                                   \
            (arr) = n_;                                                       \
            (cap) = ncap_;                                                    \
        }                                                                     \
    } while (0)

TriAnimationMixer* tri_animation_mixer_new(void* root) {
    TriObject3D* r = tri__as_object3d(root, "tri_animation_mixer_new");
    if (!r) return NULL;
    TriAnimationMixer* m = (TriAnimationMixer*)tri__alloc(sizeof(TriAnimationMixer));
    m->timeScale = 1;
    m->_state = (TriAnimationMixerState*)tri__alloc(sizeof(TriAnimationMixerState));
    m->_state->root = r;
    return m;
}

void* tri_animation_mixer_get_root(const TriAnimationMixer* mixer) { return mixer->_state->root; }

static void tri__mixer_dispatch(TriAnimationMixer* mixer, const TriAnimationEvent* e) {
    TriAnimationMixerState* s = mixer->_state;
    if (!s->listenerCount) return;
    /* EventDispatcher dispatches over a copy, so listeners may remove themselves */
    int n = s->listenerCount;
    TriMixerListener* copy = (TriMixerListener*)tri__alloc(sizeof(TriMixerListener) * (size_t)n);
    memcpy(copy, s->listeners, sizeof(TriMixerListener) * (size_t)n);
    for (int i = 0; i < n; i++)
        if (strcmp(copy[i].type, e->type) == 0) copy[i].fn(e, copy[i].user);
    tri__free(copy);
}

void tri_animation_mixer_add_event_listener(TriAnimationMixer* mixer, const char* type, TriAnimationEventFn fn, void* user) {
    TriAnimationMixerState* s = mixer->_state;
    for (int i = 0; i < s->listenerCount; i++)
        if (s->listeners[i].fn == fn && s->listeners[i].user == user && strcmp(s->listeners[i].type, type) == 0) return;
    TRI_GROW(s->listeners, s->listenerCount, s->listenerCap, TriMixerListener);
    TriMixerListener* l = &s->listeners[s->listenerCount++];
    snprintf(l->type, sizeof(l->type), "%s", type);
    l->fn = fn;
    l->user = user;
}

void tri_animation_mixer_remove_event_listener(TriAnimationMixer* mixer, const char* type, TriAnimationEventFn fn, void* user) {
    TriAnimationMixerState* s = mixer->_state;
    for (int i = 0; i < s->listenerCount; i++) {
        if (s->listeners[i].fn == fn && s->listeners[i].user == user && strcmp(s->listeners[i].type, type) == 0) {
            memmove(&s->listeners[i], &s->listeners[i + 1], sizeof(TriMixerListener) * (size_t)(s->listenerCount - i - 1));
            s->listenerCount--;
            return;
        }
    }
}

static TriObject3D* tri__action_root(const TriAnimationAction* a) {
    return a->_state->localRoot ? a->_state->localRoot : a->_state->mixer->_state->root;
}

static TriPropertyMixer* tri__find_binding(TriAnimationMixerState* s, TriObject3D* root, const char* name) {
    for (int i = 0; i < s->bindingCount; i++)
        if (s->bindings[i]->root == root && strcmp(s->bindings[i]->trackName, name) == 0) return s->bindings[i];
    return NULL;
}

static void tri__mixer_bind_action(TriAnimationMixer* mixer, TriAnimationAction* action) {
    TriAnimationMixerState* s = mixer->_state;
    TriAnimationActionState* as = action->_state;
    TriObject3D* root = tri__action_root(action);
    for (int i = 0; i < as->clip->trackCount; i++) {
        TriKeyframeTrack* track = as->clip->tracks[i];
        TriPropertyMixer* binding = tri__find_binding(s, root, track->name);
        if (binding) {
            binding->referenceCount++;
        } else {
            binding = tri__property_mixer_new(root, track);
            binding->referenceCount++;
            /* _addInactiveBinding */
            TRI_GROW(s->bindings, s->bindingCount, s->bindingCap, TriPropertyMixer*);
            binding->cacheIndex = s->bindingCount;
            s->bindings[s->bindingCount++] = binding;
        }
        as->propertyBindings[i] = binding;
        as->interpolants[i].result = binding->buffer;
    }
}

static bool tri__is_active_action(const TriAnimationAction* a) {
    int index = a->_state->cacheIndex;
    return index >= 0 && index < a->_state->mixer->_state->nActiveActions;
}

static void tri__lend_binding(TriAnimationMixerState* s, TriPropertyMixer* b) {
    int prevIndex = b->cacheIndex, lastActiveIndex = s->nActiveBindings++;
    TriPropertyMixer* firstInactive = s->bindings[lastActiveIndex];
    b->cacheIndex = lastActiveIndex;
    s->bindings[lastActiveIndex] = b;
    firstInactive->cacheIndex = prevIndex;
    s->bindings[prevIndex] = firstInactive;
}

static void tri__take_back_binding(TriAnimationMixerState* s, TriPropertyMixer* b) {
    int prevIndex = b->cacheIndex, firstInactiveIndex = --s->nActiveBindings;
    TriPropertyMixer* lastActive = s->bindings[firstInactiveIndex];
    b->cacheIndex = firstInactiveIndex;
    s->bindings[firstInactiveIndex] = b;
    lastActive->cacheIndex = prevIndex;
    s->bindings[prevIndex] = lastActive;
}

static void tri__lend_action(TriAnimationMixerState* s, TriAnimationAction* a) {
    int prevIndex = a->_state->cacheIndex, lastActiveIndex = s->nActiveActions++;
    TriAnimationAction* firstInactive = s->actions[lastActiveIndex];
    a->_state->cacheIndex = lastActiveIndex;
    s->actions[lastActiveIndex] = a;
    firstInactive->_state->cacheIndex = prevIndex;
    s->actions[prevIndex] = firstInactive;
}

static void tri__take_back_action(TriAnimationMixerState* s, TriAnimationAction* a) {
    int prevIndex = a->_state->cacheIndex, firstInactiveIndex = --s->nActiveActions;
    TriAnimationAction* lastActive = s->actions[firstInactiveIndex];
    a->_state->cacheIndex = firstInactiveIndex;
    s->actions[firstInactiveIndex] = a;
    lastActive->_state->cacheIndex = prevIndex;
    s->actions[prevIndex] = lastActive;
}

static TriControlInterpolant* tri__lend_control(TriAnimationMixerState* s) {
    int lastActiveIndex = s->nActiveControls++;
    if (lastActiveIndex >= s->controlCount) {
        TRI_GROW(s->controls, s->controlCount, s->controlCap, TriControlInterpolant*);
        TriControlInterpolant* ci = (TriControlInterpolant*)tri__alloc(sizeof(TriControlInterpolant));
        ci->cacheIndex = lastActiveIndex;
        s->controls[s->controlCount++] = ci;
    }
    return s->controls[lastActiveIndex];
}

static void tri__take_back_control(TriAnimationMixerState* s, TriControlInterpolant* ci) {
    int prevIndex = ci->cacheIndex, firstInactiveIndex = --s->nActiveControls;
    TriControlInterpolant* lastActive = s->controls[firstInactiveIndex];
    ci->cacheIndex = firstInactiveIndex;
    s->controls[firstInactiveIndex] = ci;
    lastActive->cacheIndex = prevIndex;
    s->controls[prevIndex] = lastActive;
}

static void tri__activate_action(TriAnimationAction* a) {
    if (tri__is_active_action(a)) return;
    TriAnimationMixerState* s = a->_state->mixer->_state;
    TriAnimationActionState* as = a->_state;
    for (int i = 0; i < as->clip->trackCount; i++) {
        TriPropertyMixer* b = as->propertyBindings[i];
        if (b->useCount++ == 0) {
            tri__lend_binding(s, b);
            tri__pm_save_original_state(b);
        }
    }
    tri__lend_action(s, a);
}

static void tri__deactivate_action(TriAnimationAction* a) {
    if (!tri__is_active_action(a)) return;
    TriAnimationMixerState* s = a->_state->mixer->_state;
    TriAnimationActionState* as = a->_state;
    for (int i = 0; i < as->clip->trackCount; i++) {
        TriPropertyMixer* b = as->propertyBindings[i];
        if (--b->useCount == 0) {
            tri__pm_restore_original_state(b);
            tri__take_back_binding(s, b);
        }
    }
    tri__take_back_action(s, a);
}

TriAnimationAction* tri_animation_mixer_existing_action(TriAnimationMixer* mixer, TriAnimationClip* clip, void* optionalRoot) {
    TriAnimationMixerState* s = mixer->_state;
    TriObject3D* root = optionalRoot ? (TriObject3D*)optionalRoot : s->root;
    for (int i = 0; i < s->actionCount; i++)
        if (s->actions[i]->_state->clip == clip && tri__action_root(s->actions[i]) == root) return s->actions[i];
    return NULL;
}

TriAnimationAction* tri_animation_mixer_clip_action(TriAnimationMixer* mixer, TriAnimationClip* clip, void* optionalRoot) {
    if (!mixer || !clip) return NULL;
    TriAnimationMixerState* s = mixer->_state;
    TriObject3D* root = optionalRoot ? tri__as_object3d(optionalRoot, "tri_animation_mixer_clip_action") : s->root;
    if (!root) return NULL;
    TriAnimationAction* existing = tri_animation_mixer_existing_action(mixer, clip, root);
    if (existing && existing->blendMode == clip->blendMode) return existing;

    TriAnimationAction* a = (TriAnimationAction*)tri__alloc(sizeof(TriAnimationAction));
    TriAnimationActionState* as = (TriAnimationActionState*)tri__alloc(sizeof(TriAnimationActionState));
    a->_state = as;
    as->mixer = mixer;
    as->clip = clip;
    as->localRoot = optionalRoot ? root : NULL;
    a->blendMode = clip->blendMode;
    as->interpolants = (TriInterpolant*)tri__alloc(sizeof(TriInterpolant) * (size_t)(clip->trackCount + 1));
    as->propertyBindings = (TriPropertyMixer**)tri__alloc(sizeof(TriPropertyMixer*) * (size_t)(clip->trackCount + 1));
    for (int i = 0; i < clip->trackCount; i++) {
        TriKeyframeTrack* t = clip->tracks[i];
        TriInterpolant* ip = &as->interpolants[i];
        ip->times = t->times;
        ip->timeCount = t->timeCount;
        ip->values = t->values;
        ip->valueSize = tri_keyframe_track_get_value_size(t);
        bool quat = t->trackType == TRI_QUATERNION_KEYFRAME_TRACK;
        if (t->_gltfCubicSpline) {
            ip->valueSize /= 3;
            ip->kind = quat ? TRI_INTERP_CUBIC_QUATERNION : TRI_INTERP_CUBIC;
        } else if (t->interpolation == TRI_INTERPOLATE_DISCRETE) {
            ip->kind = TRI_INTERP_DISCRETE;
        } else {
            ip->kind = quat ? TRI_INTERP_QUATERNION : TRI_INTERP_LINEAR;
        }
    }
    as->cacheIndex = -1;
    a->loop = TRI_LOOP_REPEAT;
    as->loopCount = -1;
    a->time = 0;
    a->timeScale = 1;
    as->effectiveTimeScale = 1;
    a->weight = 1;
    as->effectiveWeight = 1;
    a->repetitions = INFINITY;
    a->enabled = true;
    a->zeroSlopeAtStart = true;
    a->zeroSlopeAtEnd = true;

    tri__mixer_bind_action(mixer, a);
    /* _addInactiveAction */
    TRI_GROW(s->actions, s->actionCount, s->actionCap, TriAnimationAction*);
    as->cacheIndex = s->actionCount;
    s->actions[s->actionCount++] = a;
    return a;
}

TriAnimationAction* tri_animation_action_stop_fading(TriAnimationAction* a) {
    TriAnimationActionState* as = a->_state;
    if (as->weightInterpolant) {
        TriControlInterpolant* ci = as->weightInterpolant;
        as->weightInterpolant = NULL;
        tri__take_back_control(as->mixer->_state, ci);
    }
    return a;
}

TriAnimationAction* tri_animation_action_stop_warping(TriAnimationAction* a) {
    TriAnimationActionState* as = a->_state;
    if (as->timeScaleInterpolant) {
        TriControlInterpolant* ci = as->timeScaleInterpolant;
        as->timeScaleInterpolant = NULL;
        tri__take_back_control(as->mixer->_state, ci);
    }
    as->hasRestoreTimeScale = false;
    return a;
}

TriAnimationAction* tri_animation_action_play(TriAnimationAction* a) {
    tri__activate_action(a);
    return a;
}

TriAnimationAction* tri_animation_action_reset(TriAnimationAction* a) {
    a->paused = false;
    a->enabled = true;
    a->time = 0;
    a->_state->loopCount = -1;
    a->_state->hasStartTime = false;
    tri_animation_action_stop_fading(a);
    return tri_animation_action_stop_warping(a);
}

TriAnimationAction* tri_animation_action_stop(TriAnimationAction* a) {
    tri__deactivate_action(a);
    return tri_animation_action_reset(a);
}

bool tri_animation_action_is_running(const TriAnimationAction* a) {
    return a->enabled && !a->paused && a->timeScale != 0 && !a->_state->hasStartTime && tri__is_active_action(a);
}

bool tri_animation_action_is_scheduled(const TriAnimationAction* a) { return tri__is_active_action(a); }

TriAnimationAction* tri_animation_action_start_at(TriAnimationAction* a, double time) {
    a->_state->hasStartTime = true;
    a->_state->startTime = time;
    return a;
}

TriAnimationAction* tri_animation_action_set_loop(TriAnimationAction* a, TriLoopMode mode, double repetitions) {
    a->loop = mode;
    a->repetitions = repetitions;
    return a;
}

TriAnimationAction* tri_animation_action_set_effective_weight(TriAnimationAction* a, double weight) {
    a->weight = weight;
    a->_state->effectiveWeight = a->enabled ? weight : 0;
    return tri_animation_action_stop_fading(a);
}

double tri_animation_action_get_effective_weight(const TriAnimationAction* a) { return a->_state->effectiveWeight; }

static TriAnimationAction* tri__schedule_fading(TriAnimationAction* a, double duration, double weightNow, double weightThen) {
    TriAnimationActionState* as = a->_state;
    double now = as->mixer->time;
    if (!as->weightInterpolant) as->weightInterpolant = tri__lend_control(as->mixer->_state);
    TriControlInterpolant* ci = as->weightInterpolant;
    ci->times[0] = (float)now;
    ci->values[0] = (float)weightNow;
    ci->times[1] = (float)(now + duration);
    ci->values[1] = (float)weightThen;
    return a;
}

TriAnimationAction* tri_animation_action_fade_in(TriAnimationAction* a, double duration) { return tri__schedule_fading(a, duration, 0, 1); }
TriAnimationAction* tri_animation_action_fade_out(TriAnimationAction* a, double duration) { return tri__schedule_fading(a, duration, 1, 0); }

TriAnimationAction* tri_animation_action_warp(TriAnimationAction* a, double startTimeScale, double endTimeScale, double duration) {
    TriAnimationActionState* as = a->_state;
    double now = as->mixer->time, timeScale = a->timeScale;
    if (!as->timeScaleInterpolant) as->timeScaleInterpolant = tri__lend_control(as->mixer->_state);
    TriControlInterpolant* ci = as->timeScaleInterpolant;
    ci->times[0] = (float)now;
    ci->times[1] = (float)(now + duration);
    ci->values[0] = (float)(startTimeScale / timeScale);
    ci->values[1] = (float)(endTimeScale / timeScale);
    return a;
}

TriAnimationAction* tri_animation_action_cross_fade_from(TriAnimationAction* a, TriAnimationAction* fadeOutAction, double duration, bool warp) {
    tri_animation_action_fade_out(fadeOutAction, duration);
    tri_animation_action_fade_in(a, duration);
    if (warp) {
        double fadeInDuration = a->_state->clip->duration, fadeOutDuration = fadeOutAction->_state->clip->duration;
        double startEndRatio = fadeOutDuration / fadeInDuration, endStartRatio = fadeInDuration / fadeOutDuration;
        fadeOutAction->_state->hasRestoreTimeScale = true;
        fadeOutAction->_state->restoreTimeScale = fadeOutAction->timeScale;
        a->_state->hasRestoreTimeScale = true;
        a->_state->restoreTimeScale = a->timeScale;
        tri_animation_action_warp(fadeOutAction, 1.0, startEndRatio, duration);
        tri_animation_action_warp(a, endStartRatio, 1.0, duration);
    }
    return a;
}

TriAnimationAction* tri_animation_action_cross_fade_to(TriAnimationAction* a, TriAnimationAction* fadeInAction, double duration, bool warp) {
    return tri_animation_action_cross_fade_from(fadeInAction, a, duration, warp);
}

TriAnimationAction* tri_animation_action_set_effective_time_scale(TriAnimationAction* a, double timeScale) {
    a->timeScale = timeScale;
    a->_state->effectiveTimeScale = a->paused ? 0 : timeScale;
    return tri_animation_action_stop_warping(a);
}

double tri_animation_action_get_effective_time_scale(const TriAnimationAction* a) { return a->_state->effectiveTimeScale; }

TriAnimationAction* tri_animation_action_set_duration(TriAnimationAction* a, double duration) {
    a->timeScale = a->_state->clip->duration / duration;
    return tri_animation_action_stop_warping(a);
}

TriAnimationAction* tri_animation_action_sync_with(TriAnimationAction* a, const TriAnimationAction* other) {
    a->time = other->time;
    a->timeScale = other->timeScale;
    return tri_animation_action_stop_warping(a);
}

TriAnimationAction* tri_animation_action_halt(TriAnimationAction* a, double duration) {
    return tri_animation_action_warp(a, a->_state->effectiveTimeScale, 0, duration);
}

TriAnimationMixer* tri_animation_action_get_mixer(const TriAnimationAction* a) { return a->_state->mixer; }
TriAnimationClip* tri_animation_action_get_clip(const TriAnimationAction* a) { return a->_state->clip; }
void* tri_animation_action_get_root(const TriAnimationAction* a) { return tri__action_root(a); }

static double tri__update_weight(TriAnimationAction* a, double time) {
    double weight = 0;
    if (a->enabled) {
        weight = a->weight;
        TriControlInterpolant* ci = a->_state->weightInterpolant;
        if (ci) {
            double value = tri__control_evaluate(ci, time);
            weight *= value;
            if (time > ci->times[1]) {
                tri_animation_action_stop_fading(a);
                if (value == 0) a->enabled = false;
            }
        }
    }
    a->_state->effectiveWeight = weight;
    return weight;
}

static double tri__update_time_scale(TriAnimationAction* a, double time) {
    double timeScale = 0;
    if (!a->paused) {
        timeScale = a->timeScale;
        TriControlInterpolant* ci = a->_state->timeScaleInterpolant;
        if (ci) {
            double value = tri__control_evaluate(ci, time);
            timeScale *= value;
            if (time > ci->times[1]) {
                if (timeScale == 0) {
                    a->paused = true;
                } else {
                    if (a->_state->hasRestoreTimeScale) timeScale = a->_state->restoreTimeScale;
                    a->timeScale = timeScale;
                }
                tri_animation_action_stop_warping(a);
            }
        }
    }
    a->_state->effectiveTimeScale = timeScale;
    return timeScale;
}

static double tri__update_time(TriAnimationAction* a, double deltaTime) {
    TriAnimationActionState* as = a->_state;
    double duration = as->clip->duration;
    double time = a->time + deltaTime;
    int loopCount = as->loopCount;
    bool pingPong = a->loop == TRI_LOOP_PING_PONG;
    if (deltaTime == 0) {
        if (loopCount == -1) return time;
        return (pingPong && (loopCount & 1) == 1) ? duration - time : time;
    }
    if (a->loop == TRI_LOOP_ONCE) {
        if (loopCount == -1) as->loopCount = 0;
        bool stop = true;
        if (time >= duration) time = duration;
        else if (time < 0) time = 0;
        else { a->time = time; stop = false; }
        if (stop) {
            if (a->clampWhenFinished) a->paused = true;
            else a->enabled = false;
            a->time = time;
            TriAnimationEvent e = { "finished", a, 0, deltaTime < 0 ? -1 : 1 };
            tri__mixer_dispatch(as->mixer, &e);
        }
    } else {
        if (loopCount == -1 && deltaTime >= 0) loopCount = 0;
        if (time >= duration || time < 0) {
            double loopDelta = floor(time / duration);
            time -= duration * loopDelta;
            loopCount += (int)fabs(loopDelta);
            double pending = a->repetitions - loopCount;
            if (pending <= 0) {
                if (a->clampWhenFinished) a->paused = true;
                else a->enabled = false;
                time = deltaTime > 0 ? duration : 0;
                a->time = time;
                TriAnimationEvent e = { "finished", a, 0, deltaTime > 0 ? 1 : -1 };
                tri__mixer_dispatch(as->mixer, &e);
            } else {
                as->loopCount = loopCount;
                a->time = time;
                TriAnimationEvent e = { "loop", a, loopDelta, 0 };
                tri__mixer_dispatch(as->mixer, &e);
            }
        } else {
            as->loopCount = loopCount;
            a->time = time;
        }
        if (pingPong && (loopCount & 1) == 1) return duration - time;
    }
    return time;
}

static void tri__action_update(TriAnimationAction* a, double time, double deltaTime, double timeDirection, int accuIndex) {
    TriAnimationActionState* as = a->_state;
    if (!a->enabled) {
        tri__update_weight(a, time);
        return;
    }
    if (as->hasStartTime) {
        double timeRunning = (time - as->startTime) * timeDirection;
        if (timeRunning < 0 || timeDirection == 0) {
            deltaTime = 0;
        } else {
            as->hasStartTime = false;
            deltaTime = timeDirection * timeRunning;
        }
    }
    deltaTime *= tri__update_time_scale(a, time);
    double clipTime = tri__update_time(a, deltaTime);
    double weight = tri__update_weight(a, time);
    if (weight > 0) {
        int n = as->clip->trackCount;
        if (a->blendMode == TRI_ADDITIVE_ANIMATION_BLEND_MODE) {
            for (int j = 0; j < n; j++) {
                tri__interp_evaluate(&as->interpolants[j], clipTime);
                tri__pm_accumulate_additive(as->propertyBindings[j], weight);
            }
        } else {
            for (int j = 0; j < n; j++) {
                tri__interp_evaluate(&as->interpolants[j], clipTime);
                tri__pm_accumulate(as->propertyBindings[j], accuIndex, weight);
            }
        }
    }
}

void tri_animation_mixer_update(TriAnimationMixer* mixer, double deltaTime) {
    TriAnimationMixerState* s = mixer->_state;
    deltaTime *= mixer->timeScale;
    double time = mixer->time += deltaTime;
    double timeDirection = deltaTime > 0 ? 1 : (deltaTime < 0 ? -1 : 0);
    int accuIndex = s->accuIndex ^= 1;
    int nActions = s->nActiveActions;
    for (int i = 0; i != nActions; i++) tri__action_update(s->actions[i], time, deltaTime, timeDirection, accuIndex);
    for (int i = 0; i != s->nActiveBindings; i++) tri__pm_apply(s->bindings[i], accuIndex);
}

void tri_animation_mixer_set_time(TriAnimationMixer* mixer, double time) {
    mixer->time = 0;
    for (int i = 0; i < mixer->_state->actionCount; i++) mixer->_state->actions[i]->time = 0;
    tri_animation_mixer_update(mixer, time);
}

void tri_animation_mixer_stop_all_action(TriAnimationMixer* mixer) {
    for (int i = mixer->_state->nActiveActions - 1; i >= 0; i--) tri_animation_action_stop(mixer->_state->actions[i]);
}

void tri_animation_mixer_free(TriAnimationMixer* mixer) {
    if (!mixer) return;
    TriAnimationMixerState* s = mixer->_state;
    for (int i = 0; i < s->actionCount; i++) {
        tri__free(s->actions[i]->_state->interpolants);
        tri__free(s->actions[i]->_state->propertyBindings);
        tri__free(s->actions[i]->_state);
        tri__free(s->actions[i]);
    }
    for (int i = 0; i < s->bindingCount; i++) {
        tri__free(s->bindings[i]->buffer);
        tri__free(s->bindings[i]);
    }
    for (int i = 0; i < s->controlCount; i++) tri__free(s->controls[i]);
    tri__free(s->actions);
    tri__free(s->bindings);
    tri__free(s->controls);
    tri__free(s->listeners);
    tri__free(s);
    tri__free(mixer);
}
