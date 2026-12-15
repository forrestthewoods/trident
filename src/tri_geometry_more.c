/* tri_geometry_more.c -- CylinderGeometry, ConeGeometry, CircleGeometry, RingGeometry,
   LatheGeometry, CapsuleGeometry and RoundedBoxGeometry (examples/jsm/geometries), ported
   from three.js r187 (MIT License, Copyright 2010-2026 three.js authors).
   The math runs in double like JavaScript and is stored as float32, as three.js does. */
#include "tri_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PUSH3(arr, a, b, c) do { tri__fa_push(&(arr), (float)(a)); tri__fa_push(&(arr), (float)(b)); tri__fa_push(&(arr), (float)(c)); } while (0)
#define PUSH2(arr, a, b) do { tri__fa_push(&(arr), (float)(a)); tri__fa_push(&(arr), (float)(b)); } while (0)
#define IDX3(b, x, y, z) do { tri__ia_push(&(b).indices, (uint32_t)(x)); tri__ia_push(&(b).indices, (uint32_t)(y)); tri__ia_push(&(b).indices, (uint32_t)(z)); } while (0)

static void tri__normalize3(double* x, double* y, double* z) {
    double l = sqrt(*x * *x + *y * *y + *z * *z);
    if (l == 0) l = 1;   /* Vector3.normalize: divideScalar(length || 1) */
    *x /= l; *y /= l; *z /= l;
}

/* -------------------------------------------------------------------------- */
/* CylinderGeometry / ConeGeometry                                             */
/* -------------------------------------------------------------------------- */

TriBufferGeometry* tri_cylinder_geometry_new(float radiusTopF, float radiusBottomF, float heightF, int radialSegments,
                                             int heightSegments, bool openEnded, float thetaStartF, float thetaLengthF) {
    const double radiusTop = radiusTopF, radiusBottom = radiusBottomF, height = heightF;
    const double thetaStart = thetaStartF, thetaLength = thetaLengthF;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    TriGeometryBuilder b = { 0 };
    uint32_t index = 0;
    const double halfHeight = height / 2;
    int groupStart = 0;

    /* generateTorso */
    {
        uint32_t* indexArray = (uint32_t*)malloc(sizeof(uint32_t) * (size_t)(heightSegments + 1) * (size_t)(radialSegments + 1));
        int groupCount = 0;
        const double slope = (radiusBottom - radiusTop) / height;
        for (int y = 0; y <= heightSegments; y++) {
            const double v = (double)y / heightSegments;
            const double radius = v * (radiusBottom - radiusTop) + radiusTop;
            for (int x = 0; x <= radialSegments; x++) {
                const double u = (double)x / radialSegments;
                const double theta = u * thetaLength + thetaStart;
                const double sinTheta = sin(theta), cosTheta = cos(theta);
                PUSH3(b.vertices, radius * sinTheta, -v * height + halfHeight, radius * cosTheta);
                double nx = sinTheta, ny = slope, nz = cosTheta;
                tri__normalize3(&nx, &ny, &nz);
                PUSH3(b.normals, nx, ny, nz);
                PUSH2(b.uvs, u, 1 - v);
                indexArray[y * (radialSegments + 1) + x] = index++;
            }
        }
        for (int x = 0; x < radialSegments; x++) {
            for (int y = 0; y < heightSegments; y++) {
                const uint32_t a = indexArray[y * (radialSegments + 1) + x];
                const uint32_t bb = indexArray[(y + 1) * (radialSegments + 1) + x];
                const uint32_t c = indexArray[(y + 1) * (radialSegments + 1) + x + 1];
                const uint32_t d = indexArray[y * (radialSegments + 1) + x + 1];
                if (radiusTop > 0 || y != 0) { IDX3(b, a, bb, d); groupCount += 3; }
                if (radiusBottom > 0 || y != heightSegments - 1) { IDX3(b, bb, c, d); groupCount += 3; }
            }
        }
        free(indexArray);
        tri_buffer_geometry_add_group(g, groupStart, groupCount, 0);
        groupStart += groupCount;
    }

    /* generateCap */
    for (int cap = 0; cap < 2 && !openEnded; cap++) {
        const bool top = cap == 0;
        if (top ? !(radiusTop > 0) : !(radiusBottom > 0)) continue;
        const uint32_t centerIndexStart = index;
        int groupCount = 0;
        const double radius = top ? radiusTop : radiusBottom;
        const double sign = top ? 1 : -1;
        for (int x = 1; x <= radialSegments; x++) {
            PUSH3(b.vertices, 0, halfHeight * sign, 0);
            PUSH3(b.normals, 0, sign, 0);
            PUSH2(b.uvs, 0.5, 0.5);
            index++;
        }
        const uint32_t centerIndexEnd = index;
        for (int x = 0; x <= radialSegments; x++) {
            const double u = (double)x / radialSegments;
            const double theta = u * thetaLength + thetaStart;
            const double cosTheta = cos(theta), sinTheta = sin(theta);
            PUSH3(b.vertices, radius * sinTheta, halfHeight * sign, radius * cosTheta);
            PUSH3(b.normals, 0, sign, 0);
            PUSH2(b.uvs, (cosTheta * 0.5) + 0.5, (sinTheta * 0.5 * sign) + 0.5);
            index++;
        }
        for (int x = 0; x < radialSegments; x++) {
            const uint32_t c = centerIndexStart + (uint32_t)x;
            const uint32_t i = centerIndexEnd + (uint32_t)x;
            if (top) IDX3(b, i, i + 1, c);
            else IDX3(b, i + 1, i, c);
            groupCount += 3;
        }
        tri_buffer_geometry_add_group(g, groupStart, groupCount, top ? 1 : 2);
        groupStart += groupCount;
    }
    g->type = "CylinderGeometry";
    return tri__builder_finish(&b, g);
}

TriBufferGeometry* tri_cone_geometry_new(float radius, float height, int radialSegments, int heightSegments,
                                         bool openEnded, float thetaStart, float thetaLength) {
    return tri_cylinder_geometry_new(0, radius, height, radialSegments, heightSegments, openEnded, thetaStart, thetaLength);
}

/* -------------------------------------------------------------------------- */
/* CircleGeometry / RingGeometry                                               */
/* -------------------------------------------------------------------------- */

TriBufferGeometry* tri_circle_geometry_new(float radiusF, int segments, float thetaStartF, float thetaLengthF) {
    const double radius = radiusF, thetaStart = thetaStartF, thetaLength = thetaLengthF;
    if (segments < 3) segments = 3;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    TriGeometryBuilder b = { 0 };
    PUSH3(b.vertices, 0, 0, 0);
    PUSH3(b.normals, 0, 0, 1);
    PUSH2(b.uvs, 0.5, 0.5);
    for (int s = 0; s <= segments; s++) {
        const double segment = thetaStart + (double)s / segments * thetaLength;
        const float vx = (float)(radius * cos(segment)), vy = (float)(radius * sin(segment));
        PUSH3(b.vertices, vx, vy, 0);
        PUSH3(b.normals, 0, 0, 1);
        /* three.js reads the uv back from the (float64) vertices array */
        PUSH2(b.uvs, (radius * cos(segment) / radius + 1) / 2, (radius * sin(segment) / radius + 1) / 2);
    }
    for (int i = 1; i <= segments; i++) IDX3(b, i, i + 1, 0);
    return tri__builder_finish(&b, g);
}

TriBufferGeometry* tri_ring_geometry_new(float innerRadiusF, float outerRadiusF, int thetaSegments, int phiSegments,
                                         float thetaStartF, float thetaLengthF) {
    const double innerRadius = innerRadiusF, outerRadius = outerRadiusF;
    const double thetaStart = thetaStartF, thetaLength = thetaLengthF;
    if (thetaSegments < 3) thetaSegments = 3;
    if (phiSegments < 1) phiSegments = 1;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    TriGeometryBuilder b = { 0 };
    double radius = innerRadius;
    const double radiusStep = (outerRadius - innerRadius) / phiSegments;
    for (int j = 0; j <= phiSegments; j++) {
        for (int i = 0; i <= thetaSegments; i++) {
            const double segment = thetaStart + (double)i / thetaSegments * thetaLength;
            const double vx = radius * cos(segment), vy = radius * sin(segment);
            PUSH3(b.vertices, vx, vy, 0);
            PUSH3(b.normals, 0, 0, 1);
            PUSH2(b.uvs, (vx / outerRadius + 1) / 2, (vy / outerRadius + 1) / 2);
        }
        radius += radiusStep;
    }
    for (int j = 0; j < phiSegments; j++) {
        const int thetaSegmentLevel = j * (thetaSegments + 1);
        for (int i = 0; i < thetaSegments; i++) {
            const int segment = i + thetaSegmentLevel;
            const int a = segment, bb = segment + thetaSegments + 1, c = segment + thetaSegments + 2, d = segment + 1;
            IDX3(b, a, bb, d);
            IDX3(b, bb, c, d);
        }
    }
    return tri__builder_finish(&b, g);
}

/* -------------------------------------------------------------------------- */
/* LatheGeometry                                                               */
/* -------------------------------------------------------------------------- */

TriBufferGeometry* tri_lathe_geometry_new(const TriVector2* points, int pointCount, int segments, float phiStartF, float phiLengthF) {
    static const TriVector2 defaults[3] = { { 0, -0.5f }, { 0.5f, 0 }, { 0, 0.5f } };
    if (!points || pointCount < 2) { points = defaults; pointCount = 3; }
    const double phiStart = phiStartF;
    double phiLength = phiLengthF;
    if (phiLength < 0) phiLength = 0;
    if (phiLength > TRI_PI * 2) phiLength = 2 * 3.141592653589793;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    TriGeometryBuilder b = { 0 };
    double* initNormals = (double*)malloc(sizeof(double) * 3 * (size_t)pointCount);
    const double inverseSegments = 1.0 / segments;
    double prev[3] = { 0, 0, 0 }, cur[3];
    for (int j = 0; j <= pointCount - 1; j++) {
        if (j == 0) {
            const double dx = (double)points[j + 1].x - points[j].x, dy = (double)points[j + 1].y - points[j].y;
            double n[3] = { dy * 1.0, -dx, dy * 0.0 };
            memcpy(prev, n, sizeof(n));
            tri__normalize3(&n[0], &n[1], &n[2]);
            memcpy(&initNormals[0], n, sizeof(n));
        } else if (j == pointCount - 1) {
            tri__normalize3(&prev[0], &prev[1], &prev[2]);
            memcpy(&initNormals[3 * j], prev, sizeof(prev));
        } else {
            const double dx = (double)points[j + 1].x - points[j].x, dy = (double)points[j + 1].y - points[j].y;
            double n[3] = { dy * 1.0, -dx, dy * 0.0 };
            memcpy(cur, n, sizeof(n));
            n[0] += prev[0]; n[1] += prev[1]; n[2] += prev[2];
            tri__normalize3(&n[0], &n[1], &n[2]);
            memcpy(&initNormals[3 * j], n, sizeof(n));
            memcpy(prev, cur, sizeof(cur));
        }
    }
    for (int i = 0; i <= segments; i++) {
        const double phi = phiStart + i * inverseSegments * phiLength;
        const double s = sin(phi), c = cos(phi);
        for (int j = 0; j <= pointCount - 1; j++) {
            PUSH3(b.vertices, points[j].x * s, points[j].y, points[j].x * c);
            PUSH2(b.uvs, (double)i / segments, (double)j / (pointCount - 1));
            PUSH3(b.normals, initNormals[3 * j + 0] * s, initNormals[3 * j + 1], initNormals[3 * j + 0] * c);
        }
    }
    for (int i = 0; i < segments; i++) {
        for (int j = 0; j < pointCount - 1; j++) {
            const int base = j + i * pointCount;
            const int a = base, bb = base + pointCount, c = base + pointCount + 1, d = base + 1;
            IDX3(b, a, bb, d);
            IDX3(b, c, d, bb);
        }
    }
    free(initNormals);
    return tri__builder_finish(&b, g);
}

/* -------------------------------------------------------------------------- */
/* CapsuleGeometry                                                             */
/* -------------------------------------------------------------------------- */

TriBufferGeometry* tri_capsule_geometry_new(float radiusF, float heightF, int capSegments, int radialSegments, int heightSegments) {
    const double radius = radiusF;
    double height = heightF;
    if (height < 0) height = 0;
    if (capSegments < 1) capSegments = 1;
    if (radialSegments < 3) radialSegments = 3;
    if (heightSegments < 1) heightSegments = 1;
    TriBufferGeometry* g = tri_buffer_geometry_new();
    TriGeometryBuilder b = { 0 };
    const double PI = 3.141592653589793;
    const double halfHeight = height / 2;
    const double capArcLength = (PI / 2) * radius;
    const double cylinderPartLength = height;
    const double totalArcLength = 2 * capArcLength + cylinderPartLength;
    const int numVerticalSegments = capSegments * 2 + heightSegments;
    const int verticesPerRow = radialSegments + 1;
    for (int iy = 0; iy <= numVerticalSegments; iy++) {
        double currentArcLength, profileY, profileRadius, normalYComponent;
        if (iy <= capSegments) {
            const double segmentProgress = (double)iy / capSegments;
            const double angle = (segmentProgress * PI) / 2;
            profileY = -halfHeight - radius * cos(angle);
            profileRadius = radius * sin(angle);
            normalYComponent = -radius * cos(angle);
            currentArcLength = segmentProgress * capArcLength;
        } else if (iy <= capSegments + heightSegments) {
            const double segmentProgress = (double)(iy - capSegments) / heightSegments;
            profileY = -halfHeight + segmentProgress * height;
            profileRadius = radius;
            normalYComponent = 0;
            currentArcLength = capArcLength + segmentProgress * cylinderPartLength;
        } else {
            const double segmentProgress = (double)(iy - capSegments - heightSegments) / capSegments;
            const double angle = (segmentProgress * PI) / 2;
            profileY = halfHeight + radius * sin(angle);
            profileRadius = radius * cos(angle);
            normalYComponent = radius * sin(angle);
            currentArcLength = capArcLength + cylinderPartLength + segmentProgress * capArcLength;
        }
        const double v = fmax(0, fmin(1, currentArcLength / totalArcLength));
        double uOffset = 0;
        if (iy == 0) uOffset = 0.5 / radialSegments;
        else if (iy == numVerticalSegments) uOffset = -0.5 / radialSegments;
        for (int ix = 0; ix <= radialSegments; ix++) {
            const double u = (double)ix / radialSegments;
            const double theta = u * PI * 2;
            const double sinTheta = sin(theta), cosTheta = cos(theta);
            PUSH3(b.vertices, -profileRadius * cosTheta, profileY, profileRadius * sinTheta);
            double nx = -profileRadius * cosTheta, ny = normalYComponent, nz = profileRadius * sinTheta;
            tri__normalize3(&nx, &ny, &nz);
            PUSH3(b.normals, nx, ny, nz);
            PUSH2(b.uvs, u + uOffset, v);
        }
        if (iy > 0) {
            const int prevIndexRow = (iy - 1) * verticesPerRow;
            for (int ix = 0; ix < radialSegments; ix++) {
                const int i1 = prevIndexRow + ix, i2 = prevIndexRow + ix + 1;
                const int i3 = iy * verticesPerRow + ix, i4 = iy * verticesPerRow + ix + 1;
                IDX3(b, i1, i2, i3);
                IDX3(b, i2, i4, i3);
            }
        }
    }
    return tri__builder_finish(&b, g);
}

/* -------------------------------------------------------------------------- */
/* RoundedBoxGeometry (examples/jsm/geometries/RoundedBoxGeometry.js)          */
/* -------------------------------------------------------------------------- */

static double tri__sign(double v) { return v > 0 ? 1 : (v < 0 ? -1 : 0); }

/* axis: 0 x, 1 y, 2 z */
static double tri__rounded_box_uv(const double faceDir[3], const double normal[3], int uvAxis, int projectionAxis,
                                  double radius, double sideLength) {
    const double PI = 3.141592653589793;
    const double totArcLength = 2 * PI * radius / 4;
    const double centerLength = fmax(sideLength - 2 * radius, 0);
    const double halfArc = PI / 4;
    double t[3] = { normal[0], normal[1], normal[2] };
    t[projectionAxis] = 0;
    tri__normalize3(&t[0], &t[1], &t[2]);
    const double arcUvRatio = 0.5 * totArcLength / (totArcLength + centerLength);
    /* Vector3.angleTo: acos(clamp(dot / sqrt(lenSq * lenSq), -1, 1)) */
    double denom = sqrt((t[0] * t[0] + t[1] * t[1] + t[2] * t[2]) *
                        (faceDir[0] * faceDir[0] + faceDir[1] * faceDir[1] + faceDir[2] * faceDir[2]));
    double angle = denom == 0 ? PI / 2 : acos(fmax(-1, fmin(1, (t[0] * faceDir[0] + t[1] * faceDir[1] + t[2] * faceDir[2]) / denom)));
    const double arcAngleRatio = 1.0 - (angle / halfArc);
    if (tri__sign(t[uvAxis]) == 1) return arcAngleRatio * arcUvRatio;
    const double lenUv = centerLength / (totArcLength + centerLength);
    return lenUv + arcUvRatio + arcUvRatio * (1.0 - arcAngleRatio);
}

TriBufferGeometry* tri_rounded_box_geometry_new(float widthF, float heightF, float depthF, int segments, float radiusF) {
    const double width = widthF, height = heightF, depth = depthF;
    const int totalSegments = segments * 2 + 1;
    double radius = fmin(fmin(width / 2, height / 2), fmin(depth / 2, (double)radiusF));
    TriBufferGeometry* g = tri_box_geometry_new(1, 1, 1, totalSegments, totalSegments, totalSegments);
    if (totalSegments == 1) return g;
    TriBufferGeometry* g2 = tri_buffer_geometry_to_non_indexed(g);
    tri_buffer_geometry_dispose(g);
    g = g2;
    g->type = "RoundedBoxGeometry";

    float* positions = (float*)tri_buffer_geometry_get_attribute(g, "position")->array;
    float* normals = (float*)tri_buffer_geometry_get_attribute(g, "normal")->array;
    float* uvs = (float*)tri_buffer_geometry_get_attribute(g, "uv")->array;
    const int len = tri_buffer_geometry_get_attribute(g, "position")->count * 3;
    const double box[3] = { width / 2 - radius, height / 2 - radius, depth / 2 - radius };
    const double faceTris = len / 6.0;
    const double halfSegmentSize = 0.5 / totalSegments;
    for (int i = 0, j = 0; i < len; i += 3, j += 2) {
        const double position[3] = { positions[i], positions[i + 1], positions[i + 2] };
        double normal[3] = { position[0], position[1], position[2] };
        for (int k = 0; k < 3; k++) normal[k] -= tri__sign(normal[k]) * halfSegmentSize;
        tri__normalize3(&normal[0], &normal[1], &normal[2]);
        for (int k = 0; k < 3; k++) {
            positions[i + k] = (float)(box[k] * tri__sign(position[k]) + normal[k] * radius);
            normals[i + k] = (float)normal[k];
        }
        const int side = (int)floor(i / faceTris);
        double u = 0, v = 0;
        switch (side) {
        case 0: { const double f[3] = { 1, 0, 0 };
            u = tri__rounded_box_uv(f, normal, 2, 1, radius, depth);
            v = 1.0 - tri__rounded_box_uv(f, normal, 1, 2, radius, height); break; }
        case 1: { const double f[3] = { -1, 0, 0 };
            u = 1.0 - tri__rounded_box_uv(f, normal, 2, 1, radius, depth);
            v = 1.0 - tri__rounded_box_uv(f, normal, 1, 2, radius, height); break; }
        case 2: { const double f[3] = { 0, 1, 0 };
            u = 1.0 - tri__rounded_box_uv(f, normal, 0, 2, radius, width);
            v = tri__rounded_box_uv(f, normal, 2, 0, radius, depth); break; }
        case 3: { const double f[3] = { 0, -1, 0 };
            u = 1.0 - tri__rounded_box_uv(f, normal, 0, 2, radius, width);
            v = 1.0 - tri__rounded_box_uv(f, normal, 2, 0, radius, depth); break; }
        case 4: { const double f[3] = { 0, 0, 1 };
            u = 1.0 - tri__rounded_box_uv(f, normal, 0, 1, radius, width);
            v = 1.0 - tri__rounded_box_uv(f, normal, 1, 0, radius, height); break; }
        case 5: { const double f[3] = { 0, 0, -1 };
            u = tri__rounded_box_uv(f, normal, 0, 1, radius, width);
            v = 1.0 - tri__rounded_box_uv(f, normal, 1, 0, radius, height); break; }
        default: u = uvs[j]; v = uvs[j + 1]; break;
        }
        uvs[j] = (float)u;
        uvs[j + 1] = (float)v;
    }
    return g;
}

/* -------------------------------------------------------------------------- */
/* PolyhedronGeometry and the Platonic solids                                  */
/* -------------------------------------------------------------------------- */

static void tri__poly_push(TriFloatArray* vb, const double v[3]) {
    tri__fa_push(vb, (float)v[0]); tri__fa_push(vb, (float)v[1]); tri__fa_push(vb, (float)v[2]);
}

/* Vector3.lerp: this += (v - this) * alpha */
static void tri__lerp3(double out[3], const double a[3], const double b[3], double t) {
    for (int k = 0; k < 3; k++) out[k] = a[k] + (b[k] - a[k]) * t;
}

/* JS arrays keep double values; vertexBuffer here holds doubles until the end */
typedef struct { double* d; int n, cap; } TriDoubleArray;
static void tri__da_push(TriDoubleArray* a, double v) {
    if (a->n == a->cap) {
        a->cap = a->cap ? a->cap * 2 : 192;
        a->d = (double*)realloc(a->d, sizeof(double) * (size_t)a->cap);
        if (!a->d) abort();
    }
    a->d[a->n++] = v;
}

static double tri__azimuth(const double v[3]) { return atan2(v[2], -v[0]); }
static double tri__inclination(const double v[3]) { return atan2(-v[1], sqrt((v[0] * v[0]) + (v[2] * v[2]))); }

static TriBufferGeometry* tri__polyhedron(const double* verticesF, const uint32_t* indices, int indexCount,
                                          float radiusF, int detail) {
    (void)tri__poly_push;
    const double PI = 3.141592653589793;
    const double radius = radiusF;
    TriDoubleArray vb = { 0 }, uvb = { 0 };
    /* subdivide( detail ) */
    for (int f = 0; f + 2 < indexCount; f += 3) {
        double a[3], b[3], c[3];
        for (int k = 0; k < 3; k++) {
            a[k] = verticesF[indices[f] * 3 + k];
            b[k] = verticesF[indices[f + 1] * 3 + k];
            c[k] = verticesF[indices[f + 2] * 3 + k];
        }
        const int cols = detail + 1;
        double* v = (double*)malloc(sizeof(double) * 3 * (size_t)(cols + 1) * (size_t)(cols + 1));
#define VIJ(i, j) (&v[((i) * (cols + 1) + (j)) * 3])
        for (int i = 0; i <= cols; i++) {
            double aj[3], bj[3];
            tri__lerp3(aj, a, c, (double)i / cols);
            tri__lerp3(bj, b, c, (double)i / cols);
            const int rows = cols - i;
            for (int j = 0; j <= rows; j++) {
                if (j == 0 && i == cols) memcpy(VIJ(i, j), aj, sizeof(aj));
                else tri__lerp3(VIJ(i, j), aj, bj, (double)j / rows);
            }
        }
        for (int i = 0; i < cols; i++) {
            for (int j = 0; j < 2 * (cols - i) - 1; j++) {
                const int k = j / 2;
                const double* p[3];
                if (j % 2 == 0) { p[0] = VIJ(i, k + 1); p[1] = VIJ(i + 1, k); p[2] = VIJ(i, k); }
                else { p[0] = VIJ(i, k + 1); p[1] = VIJ(i + 1, k + 1); p[2] = VIJ(i + 1, k); }
                for (int q = 0; q < 3; q++) for (int m = 0; m < 3; m++) tri__da_push(&vb, p[q][m]);
            }
        }
#undef VIJ
        free(v);
    }
    /* applyRadius */
    for (int i = 0; i < vb.n; i += 3) {
        double x = vb.d[i], y = vb.d[i + 1], z = vb.d[i + 2];
        tri__normalize3(&x, &y, &z);
        vb.d[i] = x * radius; vb.d[i + 1] = y * radius; vb.d[i + 2] = z * radius;
    }
    /* generateUVs */
    for (int i = 0; i < vb.n; i += 3) {
        const double* vert = &vb.d[i];
        const double u = tri__azimuth(vert) / 2 / PI + 0.5;
        const double vv = tri__inclination(vert) / PI + 0.5;
        tri__da_push(&uvb, u);
        tri__da_push(&uvb, 1 - vv);
    }
    /* correctUVs */
    for (int i = 0, j = 0; i < vb.n; i += 9, j += 6) {
        const double* a = &vb.d[i];
        const double* b = &vb.d[i + 3];
        const double* c = &vb.d[i + 6];
        const double uvx[3] = { uvb.d[j], uvb.d[j + 2], uvb.d[j + 4] };
        double centroid[3];
        for (int k = 0; k < 3; k++) centroid[k] = (a[k] + b[k] + c[k]) / 3;
        const double azi = tri__azimuth(centroid);
        const double* vecs[3] = { a, b, c };
        for (int q = 0; q < 3; q++) {
            const int stride = j + q * 2;
            if ((azi < 0) && (uvx[q] == 1)) uvb.d[stride] = uvx[q] - 1;
            if ((vecs[q][0] == 0) && (vecs[q][2] == 0)) uvb.d[stride] = azi / 2 / PI + 0.5;
        }
    }
    /* correctSeam */
    for (int i = 0; i < uvb.n; i += 6) {
        const double x0 = uvb.d[i], x1 = uvb.d[i + 2], x2 = uvb.d[i + 4];
        const double mx = fmax(x0, fmax(x1, x2)), mn = fmin(x0, fmin(x1, x2));
        if (mx > 0.9 && mn < 0.1) {
            if (x0 < 0.2) uvb.d[i] += 1;
            if (x1 < 0.2) uvb.d[i + 2] += 1;
            if (x2 < 0.2) uvb.d[i + 4] += 1;
        }
    }
    TriBufferGeometry* g = tri_buffer_geometry_new();
    g->type = "PolyhedronGeometry";
    const int count = vb.n / 3;
    TriBufferAttribute* pos = tri_buffer_attribute_new(NULL, count, 3);
    TriBufferAttribute* nrm = tri_buffer_attribute_new(NULL, count, 3);
    TriBufferAttribute* uv = tri_buffer_attribute_new(NULL, count, 2);
    for (int i = 0; i < vb.n; i++) ((float*)pos->array)[i] = ((float*)nrm->array)[i] = (float)vb.d[i];
    for (int i = 0; i < uvb.n; i++) ((float*)uv->array)[i] = (float)uvb.d[i];
    tri_buffer_geometry_set_attribute(g, "position", pos);
    tri_buffer_geometry_set_attribute(g, "normal", nrm);
    tri_buffer_geometry_set_attribute(g, "uv", uv);
    if (detail == 0) {
        tri_buffer_geometry_compute_vertex_normals(g); /* flat normals */
    } else {
        /* normalizeNormals: on the float32 values */
        float* n = (float*)nrm->array;
        for (int i = 0; i < count; i++) {
            double x = n[i * 3], y = n[i * 3 + 1], z = n[i * 3 + 2];
            tri__normalize3(&x, &y, &z);
            n[i * 3] = (float)x; n[i * 3 + 1] = (float)y; n[i * 3 + 2] = (float)z;
        }
    }
    free(vb.d);
    free(uvb.d);
    return g;
}

TriBufferGeometry* tri_polyhedron_geometry_new(const float* vertices, int vertexCount, const uint32_t* indices, int indexCount,
                                               float radius, int detail) {
    double* v = (double*)malloc(sizeof(double) * 3 * (size_t)(vertexCount > 0 ? vertexCount : 1));
    for (int i = 0; i < vertexCount * 3; i++) v[i] = vertices[i];
    TriBufferGeometry* g = tri__polyhedron(v, indices, indexCount, radius, detail);
    free(v);
    return g;
}

TriBufferGeometry* tri_icosahedron_geometry_new(float radius, int detail) {
    const double t = (1 + sqrt(5.0)) / 2;
    const double vertices[] = { -1, t, 0, 1, t, 0, -1, -t, 0, 1, -t, 0, 0, -1, t, 0, 1, t, 0, -1, -t, 0, 1, -t, t, 0, -1, t, 0, 1, -t, 0, -1, -t, 0, 1 };
    static const uint32_t indices[] = { 0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
                                        3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1 };
    TriBufferGeometry* g = tri__polyhedron(vertices, indices, 60, radius, detail);
    g->type = "IcosahedronGeometry";
    return g;
}

TriBufferGeometry* tri_octahedron_geometry_new(float radius, int detail) {
    static const double vertices[] = { 1, 0, 0, -1, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 1, 0, 0, -1 };
    static const uint32_t indices[] = { 0, 2, 4, 0, 4, 3, 0, 3, 5, 0, 5, 2, 1, 2, 5, 1, 5, 3, 1, 3, 4, 1, 4, 2 };
    TriBufferGeometry* g = tri__polyhedron(vertices, indices, 24, radius, detail);
    g->type = "OctahedronGeometry";
    return g;
}

TriBufferGeometry* tri_tetrahedron_geometry_new(float radius, int detail) {
    static const double vertices[] = { 1, 1, 1, -1, -1, 1, -1, 1, -1, 1, -1, -1 };
    static const uint32_t indices[] = { 2, 1, 0, 0, 3, 2, 1, 3, 0, 2, 3, 1 };
    TriBufferGeometry* g = tri__polyhedron(vertices, indices, 12, radius, detail);
    g->type = "TetrahedronGeometry";
    return g;
}

TriBufferGeometry* tri_dodecahedron_geometry_new(float radius, int detail) {
    const double t = (1 + sqrt(5.0)) / 2;
    const double r = 1 / t;
    const double vertices[] = { -1, -1, -1, -1, -1, 1, -1, 1, -1, -1, 1, 1, 1, -1, -1, 1, -1, 1, 1, 1, -1, 1, 1, 1,
                               0, -r, -t, 0, -r, t, 0, r, -t, 0, r, t, -r, -t, 0, -r, t, 0, r, -t, 0, r, t, 0,
                               -t, 0, -r, t, 0, -r, -t, 0, r, t, 0, r };
    static const uint32_t indices[] = { 3, 11, 7, 3, 7, 15, 3, 15, 13, 7, 19, 17, 7, 17, 6, 7, 6, 15, 17, 4, 8, 17, 8, 10, 17, 10, 6,
        8, 0, 16, 8, 16, 2, 8, 2, 10, 0, 12, 1, 0, 1, 18, 0, 18, 16, 6, 10, 2, 6, 2, 13, 6, 13, 15, 2, 16, 18, 2, 18, 3, 2, 3, 13,
        18, 1, 9, 18, 9, 11, 18, 11, 3, 4, 14, 12, 4, 12, 0, 4, 0, 8, 11, 9, 5, 11, 5, 19, 11, 19, 7, 19, 5, 14, 19, 14, 4, 19, 4, 17,
        1, 12, 14, 1, 14, 5, 1, 5, 9 };
    TriBufferGeometry* g = tri__polyhedron(vertices, indices, 108, radius, detail);
    g->type = "DodecahedronGeometry";
    return g;
}
