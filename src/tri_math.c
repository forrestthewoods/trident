/* tri_math.c -- vectors, quaternions, euler angles, matrices and colors.
   Algorithms are adapted from three.js's math library (MIT License, see
   THIRD_PARTY_NOTICES.md). Conventions follow three.js exactly (column-major matrices, right-handed,
   Euler order semantics, sRGB <-> linear conversion). */
#include "tri_internal.h"

float tri_deg_to_rad(float degrees) { return degrees * (TRI_PI / 180.0f); }
float tri_rad_to_deg(float radians) { return radians * (180.0f / TRI_PI); }
float tri_clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float tri_lerp(float x, float y, float t) { return (1.0f - t) * x + t * y; }

/* -------------------------------------------------------------------------- */
/* Vector3                                                                     */
/* -------------------------------------------------------------------------- */

TriVector3 tri_vec3_add(TriVector3 a, TriVector3 b) { return tri_vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
TriVector3 tri_vec3_sub(TriVector3 a, TriVector3 b) { return tri_vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
TriVector3 tri_vec3_multiply(TriVector3 a, TriVector3 b) { return tri_vec3(a.x * b.x, a.y * b.y, a.z * b.z); }
TriVector3 tri_vec3_multiply_scalar(TriVector3 v, float s) { return tri_vec3(v.x * s, v.y * s, v.z * s); }
TriVector3 tri_vec3_negate(TriVector3 v) { return tri_vec3(-v.x, -v.y, -v.z); }
float tri_vec3_dot(TriVector3 a, TriVector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

TriVector3 tri_vec3_cross(TriVector3 a, TriVector3 b) {
    return tri_vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

float tri_vec3_length_sq(TriVector3 v) { return v.x * v.x + v.y * v.y + v.z * v.z; }
float tri_vec3_length(TriVector3 v) { return sqrtf(tri_vec3_length_sq(v)); }
float tri_vec3_distance_to(TriVector3 a, TriVector3 b) { return tri_vec3_length(tri_vec3_sub(a, b)); }
float tri_vec3_distance_to_squared(TriVector3 a, TriVector3 b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}
TriVector3 tri_vec3_add_scaled_vector(TriVector3 v, TriVector3 a, float s) {
    return tri_vec3(v.x + a.x * s, v.y + a.y * s, v.z + a.z * s);
}

TriVector3 tri_vec3_normalize(TriVector3 v) {
    float len = tri_vec3_length(v);
    return tri_vec3_multiply_scalar(v, 1.0f / (len != 0.0f ? len : 1.0f));
}

TriVector3 tri_vec3_lerp(TriVector3 a, TriVector3 b, float t) {
    return tri_vec3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

TriVector3 tri_vec3_apply_matrix4(TriVector3 v, const TriMatrix4* m) {
    const float* e = m->elements;
    float w = 1.0f / (e[3] * v.x + e[7] * v.y + e[11] * v.z + e[15]);
    return tri_vec3((e[0] * v.x + e[4] * v.y + e[8] * v.z + e[12]) * w,
                    (e[1] * v.x + e[5] * v.y + e[9] * v.z + e[13]) * w,
                    (e[2] * v.x + e[6] * v.y + e[10] * v.z + e[14]) * w);
}

TriVector3 tri_vec3_apply_quaternion(TriVector3 v, TriQuaternion q) {
    /* t = 2 * cross(q.xyz, v); v' = v + q.w * t + cross(q.xyz, t) */
    float tx = 2.0f * (q.y * v.z - q.z * v.y);
    float ty = 2.0f * (q.z * v.x - q.x * v.z);
    float tz = 2.0f * (q.x * v.y - q.y * v.x);
    return tri_vec3(v.x + q.w * tx + q.y * tz - q.z * ty,
                    v.y + q.w * ty + q.z * tx - q.x * tz,
                    v.z + q.w * tz + q.x * ty - q.y * tx);
}

TriVector3 tri_vec3_transform_direction(TriVector3 v, const TriMatrix4* m) {
    const float* e = m->elements;
    TriVector3 r = tri_vec3(e[0] * v.x + e[4] * v.y + e[8] * v.z,
                            e[1] * v.x + e[5] * v.y + e[9] * v.z,
                            e[2] * v.x + e[6] * v.y + e[10] * v.z);
    return tri_vec3_normalize(r);
}

TriVector3 tri_vec3_set_from_matrix_position(const TriMatrix4* m) {
    return tri_vec3(m->elements[12], m->elements[13], m->elements[14]);
}

TriVector3 tri_vec3_set_from_spherical_coords(float radius, float phi, float theta) {
    float s = sinf(phi) * radius;
    return tri_vec3(s * sinf(theta), cosf(phi) * radius, s * cosf(theta));
}

/* -------------------------------------------------------------------------- */
/* Quaternion                                                                  */
/* -------------------------------------------------------------------------- */

TriQuaternion tri_quat_identity(void) { TriQuaternion q = { 0, 0, 0, 1 }; return q; }

TriQuaternion tri_quat_set_from_euler(TriEuler e) {
    float c1 = cosf(e.x / 2), c2 = cosf(e.y / 2), c3 = cosf(e.z / 2);
    float s1 = sinf(e.x / 2), s2 = sinf(e.y / 2), s3 = sinf(e.z / 2);
    TriQuaternion q;
    switch (e.order) {
    default:
    case TRI_EULER_XYZ:
        q.x = s1 * c2 * c3 + c1 * s2 * s3; q.y = c1 * s2 * c3 - s1 * c2 * s3;
        q.z = c1 * c2 * s3 + s1 * s2 * c3; q.w = c1 * c2 * c3 - s1 * s2 * s3; break;
    case TRI_EULER_YXZ:
        q.x = s1 * c2 * c3 + c1 * s2 * s3; q.y = c1 * s2 * c3 - s1 * c2 * s3;
        q.z = c1 * c2 * s3 - s1 * s2 * c3; q.w = c1 * c2 * c3 + s1 * s2 * s3; break;
    case TRI_EULER_ZXY:
        q.x = s1 * c2 * c3 - c1 * s2 * s3; q.y = c1 * s2 * c3 + s1 * c2 * s3;
        q.z = c1 * c2 * s3 + s1 * s2 * c3; q.w = c1 * c2 * c3 - s1 * s2 * s3; break;
    case TRI_EULER_ZYX:
        q.x = s1 * c2 * c3 - c1 * s2 * s3; q.y = c1 * s2 * c3 + s1 * c2 * s3;
        q.z = c1 * c2 * s3 - s1 * s2 * c3; q.w = c1 * c2 * c3 + s1 * s2 * s3; break;
    case TRI_EULER_YZX:
        q.x = s1 * c2 * c3 + c1 * s2 * s3; q.y = c1 * s2 * c3 + s1 * c2 * s3;
        q.z = c1 * c2 * s3 - s1 * s2 * c3; q.w = c1 * c2 * c3 - s1 * s2 * s3; break;
    case TRI_EULER_XZY:
        q.x = s1 * c2 * c3 - c1 * s2 * s3; q.y = c1 * s2 * c3 - s1 * c2 * s3;
        q.z = c1 * c2 * s3 + s1 * s2 * c3; q.w = c1 * c2 * c3 + s1 * s2 * s3; break;
    }
    return q;
}

TriQuaternion tri_quat_set_from_axis_angle(TriVector3 axis, float angle) {
    /* axis is assumed normalized */
    float half = angle / 2, s = sinf(half);
    TriQuaternion q = { axis.x * s, axis.y * s, axis.z * s, cosf(half) };
    return q;
}

TriQuaternion tri_quat_set_from_rotation_matrix(const TriMatrix4* m) {
    /* upper 3x3 of m is assumed to be a pure rotation (unscaled) */
    const float* te = m->elements;
    float m11 = te[0], m12 = te[4], m13 = te[8];
    float m21 = te[1], m22 = te[5], m23 = te[9];
    float m31 = te[2], m32 = te[6], m33 = te[10];
    float trace = m11 + m22 + m33, s;
    TriQuaternion q;
    if (trace > 0) {
        s = 0.5f / sqrtf(trace + 1.0f);
        q.w = 0.25f / s; q.x = (m32 - m23) * s; q.y = (m13 - m31) * s; q.z = (m21 - m12) * s;
    } else if (m11 > m22 && m11 > m33) {
        s = 2.0f * sqrtf(1.0f + m11 - m22 - m33);
        q.w = (m32 - m23) / s; q.x = 0.25f * s; q.y = (m12 + m21) / s; q.z = (m13 + m31) / s;
    } else if (m22 > m33) {
        s = 2.0f * sqrtf(1.0f + m22 - m11 - m33);
        q.w = (m13 - m31) / s; q.x = (m12 + m21) / s; q.y = 0.25f * s; q.z = (m23 + m32) / s;
    } else {
        s = 2.0f * sqrtf(1.0f + m33 - m11 - m22);
        q.w = (m21 - m12) / s; q.x = (m13 + m31) / s; q.y = (m23 + m32) / s; q.z = 0.25f * s;
    }
    return q;
}

TriQuaternion tri_quat_multiply(TriQuaternion a, TriQuaternion b) {
    TriQuaternion q;
    q.x = a.x * b.w + a.w * b.x + a.y * b.z - a.z * b.y;
    q.y = a.y * b.w + a.w * b.y + a.z * b.x - a.x * b.z;
    q.z = a.z * b.w + a.w * b.z + a.x * b.y - a.y * b.x;
    q.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    return q;
}

float tri_quat_dot(TriQuaternion a, TriQuaternion b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

TriQuaternion tri_quat_normalize(TriQuaternion q) {
    float l = sqrtf(tri_quat_dot(q, q));
    if (l == 0) return tri_quat_identity();
    l = 1.0f / l;
    q.x *= l; q.y *= l; q.z *= l; q.w *= l;
    return q;
}

TriQuaternion tri_quat_invert(TriQuaternion q) { q.x = -q.x; q.y = -q.y; q.z = -q.z; return q; }

TriQuaternion tri_quat_slerp(TriQuaternion a, TriQuaternion b, float t) {
    if (t == 0) return a;
    if (t == 1) return b;
    float x = a.x, y = a.y, z = a.z, w = a.w;
    float cosHalfTheta = w * b.w + x * b.x + y * b.y + z * b.z;
    TriQuaternion r;
    if (cosHalfTheta < 0) {
        r.w = -b.w; r.x = -b.x; r.y = -b.y; r.z = -b.z;
        cosHalfTheta = -cosHalfTheta;
    } else {
        r = b;
    }
    if (cosHalfTheta >= 1.0f) return a;
    float sqrSinHalfTheta = 1.0f - cosHalfTheta * cosHalfTheta;
    if (sqrSinHalfTheta <= 1.1920929e-07f) {
        float s = 1 - t;
        r.w = s * w + t * r.w; r.x = s * x + t * r.x; r.y = s * y + t * r.y; r.z = s * z + t * r.z;
        return tri_quat_normalize(r);
    }
    float sinHalfTheta = sqrtf(sqrSinHalfTheta);
    float halfTheta = atan2f(sinHalfTheta, cosHalfTheta);
    float ra = sinf((1 - t) * halfTheta) / sinHalfTheta, rb = sinf(t * halfTheta) / sinHalfTheta;
    TriQuaternion o = { x * ra + r.x * rb, y * ra + r.y * rb, z * ra + r.z * rb, w * ra + r.w * rb };
    return o;
}

/* -------------------------------------------------------------------------- */
/* Euler                                                                       */
/* -------------------------------------------------------------------------- */

TriEuler tri_euler(float x, float y, float z, TriEulerOrder order) { TriEuler e = { x, y, z, order }; return e; }

TriEuler tri_euler_set_from_rotation_matrix(const TriMatrix4* m, TriEulerOrder order) {
    const float* te = m->elements;
    float m11 = te[0], m12 = te[4], m13 = te[8];
    float m21 = te[1], m22 = te[5], m23 = te[9];
    float m31 = te[2], m32 = te[6], m33 = te[10];
    const float lim = 0.9999999f;
    TriEuler e = { 0, 0, 0, order };
    switch (order) {
    default:
    case TRI_EULER_XYZ:
        e.y = asinf(tri_clamp(m13, -1, 1));
        if (fabsf(m13) < lim) { e.x = atan2f(-m23, m33); e.z = atan2f(-m12, m11); }
        else { e.x = atan2f(m32, m22); e.z = 0; }
        break;
    case TRI_EULER_YXZ:
        e.x = asinf(-tri_clamp(m23, -1, 1));
        if (fabsf(m23) < lim) { e.y = atan2f(m13, m33); e.z = atan2f(m21, m22); }
        else { e.y = atan2f(-m31, m11); e.z = 0; }
        break;
    case TRI_EULER_ZXY:
        e.x = asinf(tri_clamp(m32, -1, 1));
        if (fabsf(m32) < lim) { e.y = atan2f(-m31, m33); e.z = atan2f(-m12, m22); }
        else { e.y = 0; e.z = atan2f(m21, m11); }
        break;
    case TRI_EULER_ZYX:
        e.y = asinf(-tri_clamp(m31, -1, 1));
        if (fabsf(m31) < lim) { e.x = atan2f(m32, m33); e.z = atan2f(m21, m11); }
        else { e.x = 0; e.z = atan2f(-m12, m22); }
        break;
    case TRI_EULER_YZX:
        e.z = asinf(tri_clamp(m21, -1, 1));
        if (fabsf(m21) < lim) { e.x = atan2f(-m23, m22); e.y = atan2f(-m31, m11); }
        else { e.x = 0; e.y = atan2f(m13, m33); }
        break;
    case TRI_EULER_XZY:
        e.z = asinf(-tri_clamp(m12, -1, 1));
        if (fabsf(m12) < lim) { e.x = atan2f(m32, m22); e.y = atan2f(m13, m11); }
        else { e.x = atan2f(-m23, m33); e.y = 0; }
        break;
    }
    return e;
}

TriEuler tri_euler_set_from_quaternion(TriQuaternion q, TriEulerOrder order) {
    TriMatrix4 m = tri_mat4_make_rotation_from_quaternion(q);
    return tri_euler_set_from_rotation_matrix(&m, order);
}

/* -------------------------------------------------------------------------- */
/* Matrix4 (column-major: element (row r, col c) is elements[c * 4 + r])        */
/* -------------------------------------------------------------------------- */

TriMatrix4 tri_mat4_identity(void) {
    TriMatrix4 m = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
    return m;
}

TriMatrix4 tri_mat4_set(float n11, float n12, float n13, float n14,
                        float n21, float n22, float n23, float n24,
                        float n31, float n32, float n33, float n34,
                        float n41, float n42, float n43, float n44) {
    TriMatrix4 m;
    float* te = m.elements;
    te[0] = n11; te[4] = n12; te[8] = n13;  te[12] = n14;
    te[1] = n21; te[5] = n22; te[9] = n23;  te[13] = n24;
    te[2] = n31; te[6] = n32; te[10] = n33; te[14] = n34;
    te[3] = n41; te[7] = n42; te[11] = n43; te[15] = n44;
    return m;
}

TriMatrix4 tri_mat4_multiply(const TriMatrix4* a, const TriMatrix4* b) {
    TriMatrix4 r;
    const float* ae = a->elements;
    const float* be = b->elements;
    for (int c = 0; c < 4; c++) {
        for (int row = 0; row < 4; row++) {
            r.elements[c * 4 + row] = ae[0 * 4 + row] * be[c * 4 + 0] + ae[1 * 4 + row] * be[c * 4 + 1] +
                                      ae[2 * 4 + row] * be[c * 4 + 2] + ae[3 * 4 + row] * be[c * 4 + 3];
        }
    }
    return r;
}

float tri_mat4_determinant(const TriMatrix4* m) {
    const float* te = m->elements;
    float n11 = te[0], n12 = te[4], n13 = te[8], n14 = te[12];
    float n21 = te[1], n22 = te[5], n23 = te[9], n24 = te[13];
    float n31 = te[2], n32 = te[6], n33 = te[10], n34 = te[14];
    float n41 = te[3], n42 = te[7], n43 = te[11], n44 = te[15];
    return n41 * (+n14 * n23 * n32 - n13 * n24 * n32 - n14 * n22 * n33 + n12 * n24 * n33 + n13 * n22 * n34 - n12 * n23 * n34) +
           n42 * (+n11 * n23 * n34 - n11 * n24 * n33 + n14 * n21 * n33 - n13 * n21 * n34 + n13 * n24 * n31 - n14 * n23 * n31) +
           n43 * (+n11 * n24 * n32 - n11 * n22 * n34 - n14 * n21 * n32 + n12 * n21 * n34 + n14 * n22 * n31 - n12 * n24 * n31) +
           n44 * (-n13 * n22 * n31 - n11 * n23 * n32 + n11 * n22 * n33 + n13 * n21 * n32 - n12 * n21 * n33 + n12 * n23 * n31);
}

TriMatrix4 tri_mat4_invert(const TriMatrix4* m) {
    const float* te = m->elements;
    float n11 = te[0], n21 = te[1], n31 = te[2], n41 = te[3];
    float n12 = te[4], n22 = te[5], n32 = te[6], n42 = te[7];
    float n13 = te[8], n23 = te[9], n33 = te[10], n43 = te[11];
    float n14 = te[12], n24 = te[13], n34 = te[14], n44 = te[15];

    float t11 = n23 * n34 * n42 - n24 * n33 * n42 + n24 * n32 * n43 - n22 * n34 * n43 - n23 * n32 * n44 + n22 * n33 * n44;
    float t12 = n14 * n33 * n42 - n13 * n34 * n42 - n14 * n32 * n43 + n12 * n34 * n43 + n13 * n32 * n44 - n12 * n33 * n44;
    float t13 = n13 * n24 * n42 - n14 * n23 * n42 + n14 * n22 * n43 - n12 * n24 * n43 - n13 * n22 * n44 + n12 * n23 * n44;
    float t14 = n14 * n23 * n32 - n13 * n24 * n32 - n14 * n22 * n33 + n12 * n24 * n33 + n13 * n22 * n34 - n12 * n23 * n34;

    float det = n11 * t11 + n21 * t12 + n31 * t13 + n41 * t14;
    TriMatrix4 r;
    if (det == 0) {
        memset(&r, 0, sizeof(r));
        return r;
    }
    float d = 1.0f / det;
    float* o = r.elements;
    o[0] = t11 * d;
    o[1] = (n24 * n33 * n41 - n23 * n34 * n41 - n24 * n31 * n43 + n21 * n34 * n43 + n23 * n31 * n44 - n21 * n33 * n44) * d;
    o[2] = (n22 * n34 * n41 - n24 * n32 * n41 + n24 * n31 * n42 - n21 * n34 * n42 - n22 * n31 * n44 + n21 * n32 * n44) * d;
    o[3] = (n23 * n32 * n41 - n22 * n33 * n41 - n23 * n31 * n42 + n21 * n33 * n42 + n22 * n31 * n43 - n21 * n32 * n43) * d;
    o[4] = t12 * d;
    o[5] = (n13 * n34 * n41 - n14 * n33 * n41 + n14 * n31 * n43 - n11 * n34 * n43 - n13 * n31 * n44 + n11 * n33 * n44) * d;
    o[6] = (n14 * n32 * n41 - n12 * n34 * n41 - n14 * n31 * n42 + n11 * n34 * n42 + n12 * n31 * n44 - n11 * n32 * n44) * d;
    o[7] = (n12 * n33 * n41 - n13 * n32 * n41 + n13 * n31 * n42 - n11 * n33 * n42 - n12 * n31 * n43 + n11 * n32 * n43) * d;
    o[8] = t13 * d;
    o[9] = (n14 * n23 * n41 - n13 * n24 * n41 - n14 * n21 * n43 + n11 * n24 * n43 + n13 * n21 * n44 - n11 * n23 * n44) * d;
    o[10] = (n12 * n24 * n41 - n14 * n22 * n41 + n14 * n21 * n42 - n11 * n24 * n42 - n12 * n21 * n44 + n11 * n22 * n44) * d;
    o[11] = (n13 * n22 * n41 - n12 * n23 * n41 - n13 * n21 * n42 + n11 * n23 * n42 + n12 * n21 * n43 - n11 * n22 * n43) * d;
    o[12] = t14 * d;
    o[13] = (n13 * n24 * n31 - n14 * n23 * n31 + n14 * n21 * n33 - n11 * n24 * n33 - n13 * n21 * n34 + n11 * n23 * n34) * d;
    o[14] = (n14 * n22 * n31 - n12 * n24 * n31 - n14 * n21 * n32 + n11 * n24 * n32 + n12 * n21 * n34 - n11 * n22 * n34) * d;
    o[15] = (n12 * n23 * n31 - n13 * n22 * n31 + n13 * n21 * n32 - n11 * n23 * n32 - n12 * n21 * n33 + n11 * n22 * n33) * d;
    return r;
}

TriMatrix4 tri_mat4_transpose(const TriMatrix4* m) {
    TriMatrix4 r;
    for (int c = 0; c < 4; c++)
        for (int row = 0; row < 4; row++) r.elements[c * 4 + row] = m->elements[row * 4 + c];
    return r;
}

TriMatrix4 tri_mat4_compose(TriVector3 p, TriQuaternion q, TriVector3 s) {
    TriMatrix4 m;
    float* te = m.elements;
    float x2 = q.x + q.x, y2 = q.y + q.y, z2 = q.z + q.z;
    float xx = q.x * x2, xy = q.x * y2, xz = q.x * z2;
    float yy = q.y * y2, yz = q.y * z2, zz = q.z * z2;
    float wx = q.w * x2, wy = q.w * y2, wz = q.w * z2;
    te[0] = (1 - (yy + zz)) * s.x; te[1] = (xy + wz) * s.x;       te[2] = (xz - wy) * s.x;        te[3] = 0;
    te[4] = (xy - wz) * s.y;       te[5] = (1 - (xx + zz)) * s.y; te[6] = (yz + wx) * s.y;        te[7] = 0;
    te[8] = (xz + wy) * s.z;       te[9] = (yz - wx) * s.z;       te[10] = (1 - (xx + yy)) * s.z; te[11] = 0;
    te[12] = p.x; te[13] = p.y; te[14] = p.z; te[15] = 1;
    return m;
}

void tri_mat4_decompose(const TriMatrix4* m, TriVector3* position, TriQuaternion* quaternion, TriVector3* scale) {
    const float* te = m->elements;
    float sx = tri_vec3_length(tri_vec3(te[0], te[1], te[2]));
    float sy = tri_vec3_length(tri_vec3(te[4], te[5], te[6]));
    float sz = tri_vec3_length(tri_vec3(te[8], te[9], te[10]));
    if (tri_mat4_determinant(m) < 0) sx = -sx;
    if (position) *position = tri_vec3(te[12], te[13], te[14]);
    if (quaternion) {
        TriMatrix4 r = *m;
        float isx = 1.0f / sx, isy = 1.0f / sy, isz = 1.0f / sz;
        r.elements[0] *= isx; r.elements[1] *= isx; r.elements[2] *= isx;
        r.elements[4] *= isy; r.elements[5] *= isy; r.elements[6] *= isy;
        r.elements[8] *= isz; r.elements[9] *= isz; r.elements[10] *= isz;
        *quaternion = tri_quat_set_from_rotation_matrix(&r);
    }
    if (scale) *scale = tri_vec3(sx, sy, sz);
}

TriMatrix4 tri_mat4_make_rotation_from_quaternion(TriQuaternion q) {
    return tri_mat4_compose(tri_vec3(0, 0, 0), q, tri_vec3(1, 1, 1));
}

TriMatrix4 tri_mat4_make_translation(float x, float y, float z) {
    return tri_mat4_set(1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1);
}

TriMatrix4 tri_mat4_make_scale(float x, float y, float z) {
    return tri_mat4_set(x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1);
}

TriMatrix4 tri_mat4_make_rotation_x(float t) {
    float c = cosf(t), s = sinf(t);
    return tri_mat4_set(1, 0, 0, 0, 0, c, -s, 0, 0, s, c, 0, 0, 0, 0, 1);
}

TriMatrix4 tri_mat4_make_rotation_y(float t) {
    float c = cosf(t), s = sinf(t);
    return tri_mat4_set(c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0, 0, 0, 0, 1);
}

TriMatrix4 tri_mat4_make_rotation_z(float t) {
    float c = cosf(t), s = sinf(t);
    return tri_mat4_set(c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1);
}

TriMatrix4 tri_mat4_make_rotation_axis(TriVector3 axis, float angle) {
    float c = cosf(angle), s = sinf(angle), t = 1 - c;
    float x = axis.x, y = axis.y, z = axis.z, tx = t * x, ty = t * y;
    return tri_mat4_set(tx * x + c, tx * y - s * z, tx * z + s * y, 0,
                        tx * y + s * z, ty * y + c, ty * z - s * x, 0,
                        tx * z - s * y, ty * z + s * x, t * z * z + c, 0,
                        0, 0, 0, 1);
}

TriMatrix4 tri_mat4_look_at(TriVector3 eye, TriVector3 target, TriVector3 up) {
    TriMatrix4 m = tri_mat4_identity();
    float* te = m.elements;
    TriVector3 z = tri_vec3_sub(eye, target);
    if (tri_vec3_length_sq(z) == 0) z.z = 1; /* eye and target are in the same position */
    z = tri_vec3_normalize(z);
    TriVector3 x = tri_vec3_cross(up, z);
    if (tri_vec3_length_sq(x) == 0) {
        /* up and z are parallel */
        if (fabsf(up.z) == 1) z.x += 0.0001f;
        else z.z += 0.0001f;
        z = tri_vec3_normalize(z);
        x = tri_vec3_cross(up, z);
    }
    x = tri_vec3_normalize(x);
    TriVector3 y = tri_vec3_cross(z, x);
    te[0] = x.x; te[4] = y.x; te[8] = z.x;
    te[1] = x.y; te[5] = y.y; te[9] = z.y;
    te[2] = x.z; te[6] = y.z; te[10] = z.z;
    return m;
}

/* Matches three.js WebGLCoordinateSystem: clip-space z in [-1, 1]. The shaders
   remap depth for D3D11 and Metal, so this stays identical on every backend. */
TriMatrix4 tri_mat4_make_perspective(float left, float right, float top, float bottom, float near, float far) {
    float x = 2 * near / (right - left);
    float y = 2 * near / (top - bottom);
    float a = (right + left) / (right - left);
    float b = (top + bottom) / (top - bottom);
    float c = -(far + near) / (far - near);
    float d = (-2 * far * near) / (far - near);
    return tri_mat4_set(x, 0, a, 0, 0, y, b, 0, 0, 0, c, d, 0, 0, -1, 0);
}

TriMatrix4 tri_mat4_make_orthographic(float left, float right, float top, float bottom, float near, float far) {
    float w = 1.0f / (right - left), h = 1.0f / (top - bottom), p = 1.0f / (far - near);
    float x = (right + left) * w, y = (top + bottom) * h;
    float z = (far + near) * p, zInv = -2 * p;
    return tri_mat4_set(2 * w, 0, 0, -x, 0, 2 * h, 0, -y, 0, 0, zInv, -z, 0, 0, 0, 1);
}

TriMatrix3 tri_mat3_get_normal_matrix(const TriMatrix4* m) {
    /* inverse of the upper-left 3x3, transposed */
    const float* te = m->elements;
    float n11 = te[0], n21 = te[1], n31 = te[2];
    float n12 = te[4], n22 = te[5], n32 = te[6];
    float n13 = te[8], n23 = te[9], n33 = te[10];
    float t11 = n33 * n22 - n32 * n23, t12 = n32 * n13 - n33 * n12, t13 = n23 * n12 - n22 * n13;
    float det = n11 * t11 + n21 * t12 + n31 * t13;
    TriMatrix3 r;
    if (det == 0) { memset(&r, 0, sizeof(r)); return r; }
    float d = 1.0f / det;
    float inv[9];
    inv[0] = t11 * d;
    inv[1] = (n31 * n23 - n33 * n21) * d;
    inv[2] = (n32 * n21 - n31 * n22) * d;
    inv[3] = t12 * d;
    inv[4] = (n33 * n11 - n31 * n13) * d;
    inv[5] = (n31 * n12 - n32 * n11) * d;
    inv[6] = t13 * d;
    inv[7] = (n21 * n13 - n23 * n11) * d;
    inv[8] = (n22 * n11 - n21 * n12) * d;
    /* transpose (column-major 3x3) */
    for (int c = 0; c < 3; c++)
        for (int row = 0; row < 3; row++) r.elements[c * 3 + row] = inv[row * 3 + c];
    return r;
}

/* -------------------------------------------------------------------------- */
/* Color                                                                       */
/* -------------------------------------------------------------------------- */

float tri_srgb_to_linear(float c) {
    return (c < 0.04045f) ? c * 0.0773993808f : powf(c * 0.9478672986f + 0.0521327014f, 2.4f);
}

float tri_linear_to_srgb(float c) {
    return (c < 0.0031308f) ? c * 12.92f : 1.055f * powf(c, 0.41666f) - 0.055f;
}

TriColor tri_color_rgb(float r, float g, float b) { TriColor c = { r, g, b }; return c; }

TriColor tri_color_hex(uint32_t hex) {
    TriColor c;
    c.r = tri_srgb_to_linear((float)((hex >> 16) & 255) / 255.0f);
    c.g = tri_srgb_to_linear((float)((hex >> 8) & 255) / 255.0f);
    c.b = tri_srgb_to_linear((float)(hex & 255) / 255.0f);
    return c;
}

static float tri__hue2rgb(float p, float q, float t) {
    if (t < 0) t += 1;
    if (t > 1) t -= 1;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6 * t;
    if (t < 1.0f / 2.0f) return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * 6 * (2.0f / 3.0f - t);
    return p;
}

TriColor tri_color_hsl(float h, float s, float l) {
    /* h, s, l in [0, 1]; like Color.setHSL with the default (working) color space */
    h = h - floorf(h);
    s = tri_clamp(s, 0, 1);
    l = tri_clamp(l, 0, 1);
    TriColor c;
    if (s == 0) {
        c.r = c.g = c.b = l;
    } else {
        float p = l <= 0.5f ? l * (1 + s) : l + s - (l * s);
        float q = (2 * l) - p;
        c.r = tri__hue2rgb(q, p, h + 1.0f / 3.0f);
        c.g = tri__hue2rgb(q, p, h);
        c.b = tri__hue2rgb(q, p, h - 1.0f / 3.0f);
    }
    return c; /* like three.js, setHSL values are taken as working (linear) space */
}

uint32_t tri_color_get_hex(TriColor c) {
    uint32_t r = (uint32_t)roundf(tri_clamp(tri_linear_to_srgb(c.r), 0, 1) * 255.0f);
    uint32_t g = (uint32_t)roundf(tri_clamp(tri_linear_to_srgb(c.g), 0, 1) * 255.0f);
    uint32_t b = (uint32_t)roundf(tri_clamp(tri_linear_to_srgb(c.b), 0, 1) * 255.0f);
    return (r << 16) | (g << 8) | b;
}

TriColor tri_color_multiply_scalar(TriColor c, float s) { c.r *= s; c.g *= s; c.b *= s; return c; }

TriColor tri_color_lerp(TriColor a, TriColor b, float t) {
    return tri_color_rgb(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t);
}

/* -------------------------------------------------------------------------- */
/* Random numbers                                                              */
/* -------------------------------------------------------------------------- */

/* sfc32 (Chris Doty-Humphrey's Small Fast Counting generator, public domain).
   tests/web uses the same generator in JavaScript, so ported demos that call
   Math.random() can be compared pixel for pixel against three.js. */
static uint32_t tri__rng[4];
static bool tri__rng_seeded;

static uint32_t tri__sfc32(void) {
    uint32_t* s = tri__rng;
    uint32_t t = s[0] + s[1] + s[3];
    s[3] += 1;
    s[0] = s[1] ^ (s[1] >> 9);
    s[1] = s[2] + (s[2] << 3);
    s[2] = (s[2] << 21) | (s[2] >> 11);
    s[2] += t;
    return t;
}

void tri_math_random_seed(uint32_t seed) {
    tri__rng[0] = 0x9E3779B9u;
    tri__rng[1] = 0x243F6A88u;
    tri__rng[2] = 0xB7E15162u;
    tri__rng[3] = seed;
    for (int i = 0; i < 15; i++) tri__sfc32();
    tri__rng_seeded = true;
}

double tri_math_random(void) {
    if (!tri__rng_seeded) tri_math_random_seed(1);
    return (double)tri__sfc32() / 4294967296.0;
}

float tri_rand_float(float low, float high) { return (float)(low + tri_math_random() * (high - low)); }
float tri_rand_float_spread(float range) { return (float)(range * (0.5 - tri_math_random())); }
int tri_rand_int(int low, int high) { return low + (int)floor(tri_math_random() * (high - low + 1)); }

TriQuaternion tri_quat_random(void) {
    /* Ken Shoemake, uniform random rotations (three.js Quaternion.random) */
    double theta1 = 2 * 3.141592653589793 * tri_math_random();
    double theta2 = 2 * 3.141592653589793 * tri_math_random();
    double x0 = tri_math_random();
    double r1 = sqrt(1 - x0);
    double r2 = sqrt(x0);
    TriQuaternion q = { (float)(r1 * sin(theta1)), (float)(r1 * cos(theta1)), (float)(r2 * sin(theta2)), (float)(r2 * cos(theta2)) };
    return q;
}

TriVector3 tri_vec3_apply_matrix3(TriVector3 v, const TriMatrix3* m) {
    const float* e = m->elements;
    return tri_vec3(e[0] * v.x + e[3] * v.y + e[6] * v.z,
                    e[1] * v.x + e[4] * v.y + e[7] * v.z,
                    e[2] * v.x + e[5] * v.y + e[8] * v.z);
}

TriQuaternion tri_quat_set_from_unit_vectors(TriVector3 vFrom, TriVector3 vTo) {
    /* assumes direction vectors are normalized (three.js Quaternion.setFromUnitVectors) */
    float r = tri_vec3_dot(vFrom, vTo) + 1;
    TriQuaternion q;
    if (r < 1e-8f) {
        r = 0;
        if (fabsf(vFrom.x) > fabsf(vFrom.z)) { q.x = -vFrom.y; q.y = vFrom.x; q.z = 0; q.w = r; }
        else { q.x = 0; q.y = -vFrom.z; q.z = vFrom.y; q.w = r; }
    } else {
        q.x = vFrom.y * vTo.z - vFrom.z * vTo.y;
        q.y = vFrom.z * vTo.x - vFrom.x * vTo.z;
        q.z = vFrom.x * vTo.y - vFrom.y * vTo.x;
        q.w = r;
    }
    return tri_quat_normalize(q);
}
