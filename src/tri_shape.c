/* tri_shape.c -- 2D curves, Path, Shape, ShapeUtils, ShapeGeometry and ExtrudeGeometry,
   ported from three.js r187 src/extras and src/geometries (MIT License, Copyright 2010-2026
   three.js authors). Math in double like JavaScript; geometry stored as float32. */
#include "tri_internal.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TRI_PATH_MAGIC 0x50415448u /* "PATH" */
#define TRI_JS_PI 3.141592653589793

typedef struct { double x, y; } D2;

struct TriCurve {
    TriCurveType type;
    int     arcLengthDivisions;   /* 200 */
    double* cacheArcLengths;
    int     cacheCount;
    D2      v0, v1, v2, v3;       /* line: v1, v2; quadratic: v0..v2; cubic: v0..v3 */
    D2*     points;               /* spline */
    int     pointCount;
    double  aX, aY, xRadius, yRadius, aStartAngle, aEndAngle, aRotation;
    bool    aClockwise;
};

struct TriPath {
    uint32_t   magic;
    bool       isShape;
    TriCurve** curves;
    int        curveCount, curveCap;
    bool       autoClose;
    double*    cacheLengths;
    int        cacheLengthsCount;
    D2         currentPoint;
    TriPath**  holes;
    int        holeCount;
};

typedef struct { D2* p; int n, cap; } D2Array;

static void d2_push(D2Array* a, D2 v) {
    if (a->n == a->cap) {
        a->cap = a->cap ? a->cap * 2 : 32;
        a->p = (D2*)realloc(a->p, sizeof(D2) * (size_t)a->cap);
        if (!a->p) abort();
    }
    a->p[a->n++] = v;
}

static bool d2_equals(D2 a, D2 b) { return a.x == b.x && a.y == b.y; }

/* -------------------------------------------------------------------------- */
/* Curves                                                                      */
/* -------------------------------------------------------------------------- */

static TriCurve* tri__curve_new(TriCurveType type) {
    TriCurve* c = (TriCurve*)tri__alloc(sizeof(TriCurve));
    c->type = type;
    c->arcLengthDivisions = 200;
    return c;
}

static void tri__curve_free(TriCurve* c) {
    if (!c) return;
    free(c->cacheArcLengths);
    tri__free(c->points);
    tri__free(c);
}

static double CatmullRom(double t, double p0, double p1, double p2, double p3) {
    const double v0 = (p2 - p0) * 0.5, v1 = (p3 - p1) * 0.5;
    const double t2 = t * t, t3 = t * t2;
    return (2 * p1 - 2 * p2 + v0 + v1) * t3 + (-3 * p1 + 3 * p2 - 2 * v0 - v1) * t2 + v0 * t + p1;
}

static double QuadraticBezier(double t, double p0, double p1, double p2) {
    const double k = 1 - t;
    return k * k * p0 + 2 * (1 - t) * t * p1 + t * t * p2;
}

static double CubicBezier(double t, double p0, double p1, double p2, double p3) {
    const double k = 1 - t;
    return k * k * k * p0 + 3 * k * k * t * p1 + 3 * (1 - t) * t * t * p2 + t * t * t * p3;
}

static D2 tri__curve_get_point(const TriCurve* c, double t) {
    D2 p = { 0, 0 };
    switch (c->type) {
    case TRI_LINE_CURVE:
        if (t == 1) p = c->v2;
        else { p.x = (c->v2.x - c->v1.x) * t + c->v1.x; p.y = (c->v2.y - c->v1.y) * t + c->v1.y; }
        break;
    case TRI_QUADRATIC_BEZIER_CURVE:
        p.x = QuadraticBezier(t, c->v0.x, c->v1.x, c->v2.x);
        p.y = QuadraticBezier(t, c->v0.y, c->v1.y, c->v2.y);
        break;
    case TRI_CUBIC_BEZIER_CURVE:
        p.x = CubicBezier(t, c->v0.x, c->v1.x, c->v2.x, c->v3.x);
        p.y = CubicBezier(t, c->v0.y, c->v1.y, c->v2.y, c->v3.y);
        break;
    case TRI_SPLINE_CURVE: {
        const D2* points = c->points;
        const int n = c->pointCount;
        const double pp = (n - 1) * t;
        const int intPoint = (int)floor(pp);
        const double weight = pp - intPoint;
        const D2 p0 = points[intPoint == 0 ? intPoint : intPoint - 1];
        const D2 p1 = points[intPoint];
        const D2 p2 = points[intPoint > n - 2 ? n - 1 : intPoint + 1];
        const D2 p3 = points[intPoint > n - 3 ? n - 1 : intPoint + 2];
        p.x = CatmullRom(weight, p0.x, p1.x, p2.x, p3.x);
        p.y = CatmullRom(weight, p0.y, p1.y, p2.y, p3.y);
        break;
    }
    case TRI_ELLIPSE_CURVE: {
        const double twoPi = TRI_JS_PI * 2;
        double deltaAngle = c->aEndAngle - c->aStartAngle;
        const bool samePoints = fabs(deltaAngle) < DBL_EPSILON;
        while (deltaAngle < 0) deltaAngle += twoPi;
        while (deltaAngle > twoPi) deltaAngle -= twoPi;
        if (deltaAngle < DBL_EPSILON) deltaAngle = samePoints ? 0 : twoPi;
        if (c->aClockwise && !samePoints) deltaAngle = deltaAngle == twoPi ? -twoPi : deltaAngle - twoPi;
        const double angle = c->aStartAngle + t * deltaAngle;
        double x = c->aX + c->xRadius * cos(angle);
        double y = c->aY + c->yRadius * sin(angle);
        if (c->aRotation != 0) {
            const double cs = cos(c->aRotation), sn = sin(c->aRotation);
            const double tx = x - c->aX, ty = y - c->aY;
            x = tx * cs - ty * sn + c->aX;
            y = tx * sn + ty * cs + c->aY;
        }
        p.x = x; p.y = y;
        break;
    }
    }
    return p;
}

/* Curve.getLengths(arcLengthDivisions) */
static const double* tri__curve_get_lengths(TriCurve* c) {
    const int divisions = c->arcLengthDivisions;
    if (c->cacheArcLengths && c->cacheCount == divisions + 1) return c->cacheArcLengths;
    free(c->cacheArcLengths);
    double* cache = (double*)malloc(sizeof(double) * (size_t)(divisions + 1));
    D2 last = tri__curve_get_point(c, 0);
    double sum = 0;
    cache[0] = 0;
    for (int p = 1; p <= divisions; p++) {
        D2 current = tri__curve_get_point(c, (double)p / divisions);
        sum += sqrt((current.x - last.x) * (current.x - last.x) + (current.y - last.y) * (current.y - last.y));
        cache[p] = sum;
        last = current;
    }
    c->cacheArcLengths = cache;
    c->cacheCount = divisions + 1;
    return cache;
}

static double tri__curve_get_length(TriCurve* c) {
    const double* l = tri__curve_get_lengths(c);
    return l[c->cacheCount - 1];
}

/* Curve.getUtoTmapping(u) */
static double tri__curve_u_to_t(TriCurve* c, double u) {
    const double* arcLengths = tri__curve_get_lengths(c);
    const int il = c->cacheCount;
    const double targetArcLength = u * arcLengths[il - 1];
    int low = 0, high = il - 1, i = 0;
    while (low <= high) {
        i = (int)floor(low + (high - low) / 2.0);
        const double comparison = arcLengths[i] - targetArcLength;
        if (comparison < 0) low = i + 1;
        else if (comparison > 0) high = i - 1;
        else { high = i; break; }
    }
    i = high;
    if (arcLengths[i] == targetArcLength) return (double)i / (il - 1);
    const double lengthBefore = arcLengths[i];
    const double lengthAfter = arcLengths[i + 1];
    const double segmentLength = lengthAfter - lengthBefore;
    const double segmentFraction = (targetArcLength - lengthBefore) / segmentLength;
    return (i + segmentFraction) / (il - 1);
}

static D2 tri__curve_get_point_at(TriCurve* c, double u) {
    if (c->type == TRI_LINE_CURVE) return tri__curve_get_point(c, u);  /* LineCurve overrides getPointAt */
    return tri__curve_get_point(c, tri__curve_u_to_t(c, u));
}

/* -------------------------------------------------------------------------- */
/* CurvePath / Path / Shape                                                    */
/* -------------------------------------------------------------------------- */

static TriPath* tri__path(TriPath* p, const char* func) {
    if (!p || p->magic != TRI_PATH_MAGIC) {
        TRI_LOG_ERROR("%s: not a Path or Shape", func);
        return NULL;
    }
    return p;
}

static void tri__path_add_curve(TriPath* p, TriCurve* c) {
    if (p->curveCount == p->curveCap) {
        p->curveCap = p->curveCap ? p->curveCap * 2 : 8;
        TriCurve** n = (TriCurve**)tri__alloc(sizeof(TriCurve*) * (size_t)p->curveCap);
        if (p->curveCount) memcpy(n, p->curves, sizeof(TriCurve*) * (size_t)p->curveCount);
        tri__free(p->curves);
        p->curves = n;
    }
    p->curves[p->curveCount++] = c;
}

TriPath* tri_path_new(void) {
    TriPath* p = (TriPath*)tri__alloc(sizeof(TriPath));
    p->magic = TRI_PATH_MAGIC;
    return p;
}

TriPath* tri_path_new_from_points(const TriVector2* points, int count) {
    TriPath* p = tri_path_new();
    if (points && count > 0) {
        tri_path_move_to(p, points[0].x, points[0].y);
        for (int i = 1; i < count; i++) tri_path_line_to(p, points[i].x, points[i].y);
    }
    return p;
}

TriShape* tri_shape_new(void) {
    TriShape* s = tri_path_new();
    s->isShape = true;
    return s;
}

TriShape* tri_shape_new_from_points(const TriVector2* points, int count) {
    TriShape* s = tri_path_new_from_points(points, count);
    s->isShape = true;
    return s;
}

void tri_path_move_to(TriPath* path, double x, double y) {
    if (!tri__path(path, "tri_path_move_to")) return;
    path->currentPoint = (D2){ x, y };
}

void tri_path_line_to(TriPath* path, double x, double y) {
    if (!tri__path(path, "tri_path_line_to")) return;
    TriCurve* c = tri__curve_new(TRI_LINE_CURVE);
    c->v1 = path->currentPoint;
    c->v2 = (D2){ x, y };
    tri__path_add_curve(path, c);
    path->currentPoint = (D2){ x, y };
}

void tri_path_quadratic_curve_to(TriPath* path, double aCPx, double aCPy, double aX, double aY) {
    if (!tri__path(path, "tri_path_quadratic_curve_to")) return;
    TriCurve* c = tri__curve_new(TRI_QUADRATIC_BEZIER_CURVE);
    c->v0 = path->currentPoint;
    c->v1 = (D2){ aCPx, aCPy };
    c->v2 = (D2){ aX, aY };
    tri__path_add_curve(path, c);
    path->currentPoint = (D2){ aX, aY };
}

void tri_path_bezier_curve_to(TriPath* path, double aCP1x, double aCP1y, double aCP2x, double aCP2y, double aX, double aY) {
    if (!tri__path(path, "tri_path_bezier_curve_to")) return;
    TriCurve* c = tri__curve_new(TRI_CUBIC_BEZIER_CURVE);
    c->v0 = path->currentPoint;
    c->v1 = (D2){ aCP1x, aCP1y };
    c->v2 = (D2){ aCP2x, aCP2y };
    c->v3 = (D2){ aX, aY };
    tri__path_add_curve(path, c);
    path->currentPoint = (D2){ aX, aY };
}

void tri_path_spline_thru(TriPath* path, const TriVector2* pts, int count) {
    if (!tri__path(path, "tri_path_spline_thru") || count <= 0) return;
    TriCurve* c = tri__curve_new(TRI_SPLINE_CURVE);
    c->pointCount = count + 1;
    c->points = (D2*)tri__alloc(sizeof(D2) * (size_t)c->pointCount);
    c->points[0] = path->currentPoint;
    for (int i = 0; i < count; i++) c->points[i + 1] = (D2){ pts[i].x, pts[i].y };
    tri__path_add_curve(path, c);
    path->currentPoint = (D2){ pts[count - 1].x, pts[count - 1].y };
}

void tri_path_absellipse(TriPath* path, double aX, double aY, double xRadius, double yRadius,
                         double aStartAngle, double aEndAngle, bool aClockwise, double aRotation) {
    if (!tri__path(path, "tri_path_absellipse")) return;
    TriCurve* c = tri__curve_new(TRI_ELLIPSE_CURVE);
    c->aX = aX; c->aY = aY; c->xRadius = xRadius; c->yRadius = yRadius;
    c->aStartAngle = aStartAngle; c->aEndAngle = aEndAngle; c->aClockwise = aClockwise; c->aRotation = aRotation;
    if (path->curveCount > 0) {
        D2 firstPoint = tri__curve_get_point(c, 0);
        if (!d2_equals(firstPoint, path->currentPoint)) tri_path_line_to(path, firstPoint.x, firstPoint.y);
    }
    tri__path_add_curve(path, c);
    path->currentPoint = tri__curve_get_point(c, 1);
}

void tri_path_ellipse(TriPath* path, double aX, double aY, double xRadius, double yRadius,
                      double aStartAngle, double aEndAngle, bool aClockwise, double aRotation) {
    if (!tri__path(path, "tri_path_ellipse")) return;
    tri_path_absellipse(path, aX + path->currentPoint.x, aY + path->currentPoint.y, xRadius, yRadius,
                        aStartAngle, aEndAngle, aClockwise, aRotation);
}

void tri_path_absarc(TriPath* path, double aX, double aY, double aRadius, double aStartAngle, double aEndAngle, bool aClockwise) {
    tri_path_absellipse(path, aX, aY, aRadius, aRadius, aStartAngle, aEndAngle, aClockwise, 0);
}

void tri_path_arc(TriPath* path, double aX, double aY, double aRadius, double aStartAngle, double aEndAngle, bool aClockwise) {
    if (!tri__path(path, "tri_path_arc")) return;
    tri_path_absarc(path, aX + path->currentPoint.x, aY + path->currentPoint.y, aRadius, aStartAngle, aEndAngle, aClockwise);
}

void tri_path_close_path(TriPath* path) {
    if (!tri__path(path, "tri_path_close_path") || path->curveCount == 0) return;
    D2 startPoint = tri__curve_get_point(path->curves[0], 0);
    D2 endPoint = tri__curve_get_point(path->curves[path->curveCount - 1], 1);
    if (!d2_equals(startPoint, endPoint)) {
        TriCurve* c = tri__curve_new(TRI_LINE_CURVE);
        c->v1 = endPoint;
        c->v2 = startPoint;
        tri__path_add_curve(path, c);
    }
}

void tri_path_set_auto_close(TriPath* path, bool autoClose) {
    if (tri__path(path, "tri_path_set_auto_close")) path->autoClose = autoClose;
}

void tri_shape_add_hole(TriShape* shape, TriPath* hole) {
    if (!tri__path(shape, "tri_shape_add_hole") || !tri__path(hole, "tri_shape_add_hole")) return;
    TriPath** n = (TriPath**)tri__alloc(sizeof(TriPath*) * (size_t)(shape->holeCount + 1));
    if (shape->holeCount) memcpy(n, shape->holes, sizeof(TriPath*) * (size_t)shape->holeCount);
    tri__free(shape->holes);
    shape->holes = n;
    shape->holes[shape->holeCount++] = hole;
}

int tri_path_curve_count(const TriPath* path) { return path ? path->curveCount : 0; }

static const double* tri__path_curve_lengths(TriPath* p) {
    if (p->cacheLengths && p->cacheLengthsCount == p->curveCount) return p->cacheLengths;
    tri__free(p->cacheLengths);
    p->cacheLengths = (double*)tri__alloc(sizeof(double) * (size_t)(p->curveCount > 0 ? p->curveCount : 1));
    double sums = 0;
    for (int i = 0; i < p->curveCount; i++) {
        sums += tri__curve_get_length(p->curves[i]);
        p->cacheLengths[i] = sums;
    }
    p->cacheLengthsCount = p->curveCount;
    return p->cacheLengths;
}

double tri_path_get_length(TriPath* path) {
    if (!tri__path(path, "tri_path_get_length") || path->curveCount == 0) return 0;
    return tri__path_curve_lengths(path)[path->curveCount - 1];
}

/* CurvePath.getPoint(t); returns false where three.js returns null */
static bool tri__path_point(TriPath* p, double t, D2* out) {
    const double d = t * tri_path_get_length(p);
    const double* curveLengths = tri__path_curve_lengths(p);
    for (int i = 0; i < p->curveCount; i++) {
        if (curveLengths[i] >= d) {
            const double diff = curveLengths[i] - d;
            TriCurve* curve = p->curves[i];
            const double segmentLength = tri__curve_get_length(curve);
            const double u = segmentLength == 0 ? 0 : 1 - diff / segmentLength;
            *out = tri__curve_get_point_at(curve, u);
            return true;
        }
    }
    return false;
}

TriVector2 tri_path_get_point(TriPath* path, double t) {
    D2 p = { 0, 0 };
    if (tri__path(path, "tri_path_get_point")) tri__path_point(path, t, &p);
    return (TriVector2){ (float)p.x, (float)p.y };
}

/* CurvePath.getPoints(divisions) */
static void tri__path_points(TriPath* p, int divisions, D2Array* out) {
    out->n = 0;
    bool haveLast = false;
    D2 last = { 0, 0 };
    for (int i = 0; i < p->curveCount; i++) {
        TriCurve* curve = p->curves[i];
        const int resolution = curve->type == TRI_ELLIPSE_CURVE ? divisions * 2
                             : curve->type == TRI_LINE_CURVE ? 1
                             : curve->type == TRI_SPLINE_CURVE ? divisions * curve->pointCount
                             : divisions;
        for (int d = 0; d <= resolution; d++) {
            const D2 point = tri__curve_get_point(curve, (double)d / resolution);
            if (haveLast && d2_equals(last, point)) continue; /* ensures no consecutive points are duplicates */
            d2_push(out, point);
            last = point;
            haveLast = true;
        }
    }
    if (p->autoClose && out->n > 1 && !d2_equals(out->p[out->n - 1], out->p[0])) d2_push(out, out->p[0]);
}

static int tri__to_vec2_array(const D2Array* a, TriVector2** points) {
    TriVector2* r = (TriVector2*)malloc(sizeof(TriVector2) * (size_t)(a->n > 0 ? a->n : 1));
    for (int i = 0; i < a->n; i++) r[i] = (TriVector2){ (float)a->p[i].x, (float)a->p[i].y };
    *points = r;
    return a->n;
}

int tri_path_get_points(TriPath* path, int divisions, TriVector2** points) {
    *points = NULL;
    if (!tri__path(path, "tri_path_get_points")) return 0;
    D2Array a = { 0 };
    tri__path_points(path, divisions, &a);
    int n = tri__to_vec2_array(&a, points);
    free(a.p);
    return n;
}

int tri_path_get_spaced_points(TriPath* path, int divisions, TriVector2** points) {
    *points = NULL;
    if (!tri__path(path, "tri_path_get_spaced_points")) return 0;
    D2Array a = { 0 };
    for (int i = 0; i <= divisions; i++) {
        D2 pt = { 0, 0 };
        tri__path_point(path, (double)i / divisions, &pt);
        d2_push(&a, pt);
    }
    if (path->autoClose) d2_push(&a, a.p[0]);
    int n = tri__to_vec2_array(&a, points);
    free(a.p);
    return n;
}

void tri_path_dispose(TriPath* path) {
    if (!tri__path(path, "tri_path_dispose")) return;
    for (int i = 0; i < path->curveCount; i++) tri__curve_free(path->curves[i]);
    tri__free(path->curves);
    tri__free(path->cacheLengths);
    for (int i = 0; i < path->holeCount; i++) tri_path_dispose(path->holes[i]);
    tri__free(path->holes);
    path->magic = 0;
    tri__free(path);
}

/* -------------------------------------------------------------------------- */
/* ShapeUtils                                                                  */
/* -------------------------------------------------------------------------- */

static double tri__area(const D2* contour, int n) {
    double a = 0.0;
    for (int p = n - 1, q = 0; q < n; p = q++) a += contour[p].x * contour[q].y - contour[q].x * contour[p].y;
    return a * 0.5;
}

static bool tri__is_clock_wise(const D2* pts, int n) { return tri__area(pts, n) < 0; }

static void tri__reverse(D2* p, int n) {
    for (int i = 0, j = n - 1; i < j; i++, j--) { D2 t = p[i]; p[i] = p[j]; p[j] = t; }
}

static void tri__remove_dup_end_pts(D2Array* points) {
    const int l = points->n;
    if (l > 2 && d2_equals(points->p[l - 1], points->p[0])) points->n--;
}

/* ShapeUtils.triangulateShape: mutates contour and holes (drops duplicated end points) like three.js */
static int tri__triangulate_shape(D2Array* contour, D2Array* holes, int holeCount, int** faces) {
    tri__remove_dup_end_pts(contour);
    int total = contour->n;
    for (int i = 0; i < holeCount; i++) { tri__remove_dup_end_pts(&holes[i]); total += holes[i].n; }
    double* vertices = (double*)malloc(sizeof(double) * 2 * (size_t)(total > 0 ? total : 1));
    int* holeIndices = (int*)malloc(sizeof(int) * (size_t)(holeCount > 0 ? holeCount : 1));
    int k = 0;
    for (int i = 0; i < contour->n; i++) { vertices[k++] = contour->p[i].x; vertices[k++] = contour->p[i].y; }
    int holeIndex = contour->n;
    for (int i = 0; i < holeCount; i++) {
        holeIndices[i] = holeIndex;
        holeIndex += holes[i].n;
        for (int j = 0; j < holes[i].n; j++) { vertices[k++] = holes[i].p[j].x; vertices[k++] = holes[i].p[j].y; }
    }
    int n = tri__earcut(vertices, k, holeIndices, holeCount, faces);
    free(vertices);
    free(holeIndices);
    return n / 3;
}

double tri_shape_utils_area(const TriVector2* contour, int count) {
    double a = 0.0;
    for (int p = count - 1, q = 0; q < count; p = q++)
        a += (double)contour[p].x * contour[q].y - (double)contour[q].x * contour[p].y;
    return a * 0.5;
}

bool tri_shape_utils_is_clock_wise(const TriVector2* points, int count) { return tri_shape_utils_area(points, count) < 0; }

int tri_shape_utils_triangulate_shape(const TriVector2* contour, int contourCount,
                                      const TriVector2* const* holes, const int* holeCounts, int holeCount, int** faces) {
    D2Array c = { 0 };
    for (int i = 0; i < contourCount; i++) d2_push(&c, (D2){ contour[i].x, contour[i].y });
    D2Array* h = (D2Array*)tri__alloc(sizeof(D2Array) * (size_t)(holeCount > 0 ? holeCount : 1));
    for (int i = 0; i < holeCount; i++)
        for (int j = 0; j < holeCounts[i]; j++) d2_push(&h[i], (D2){ holes[i][j].x, holes[i][j].y });
    int n = tri__triangulate_shape(&c, h, holeCount, faces);
    free(c.p);
    for (int i = 0; i < holeCount; i++) free(h[i].p);
    tri__free(h);
    return n;
}

/* shape.extractPoints(divisions) */
typedef struct { D2Array shape; D2Array* holes; int holeCount; } TriShapePoints;

static void tri__extract_points(TriPath* shape, int divisions, TriShapePoints* out) {
    memset(out, 0, sizeof(*out));
    tri__path_points(shape, divisions, &out->shape);
    out->holeCount = shape->holeCount;
    out->holes = (D2Array*)tri__alloc(sizeof(D2Array) * (size_t)(shape->holeCount > 0 ? shape->holeCount : 1));
    for (int i = 0; i < shape->holeCount; i++) tri__path_points(shape->holes[i], divisions, &out->holes[i]);
}

static void tri__shape_points_free(TriShapePoints* sp) {
    free(sp->shape.p);
    for (int i = 0; i < sp->holeCount; i++) free(sp->holes[i].p);
    tri__free(sp->holes);
}

/* -------------------------------------------------------------------------- */
/* ShapeGeometry                                                               */
/* -------------------------------------------------------------------------- */

static int tri__shape_geometry_add(TriGeometryBuilder* b, TriPath* shape, int curveSegments) {
    const uint32_t indexOffset = (uint32_t)(b->vertices.len / 3);
    TriShapePoints points;
    tri__extract_points(shape, curveSegments, &points);
    D2Array* shapeVertices = &points.shape;
    if (!tri__is_clock_wise(shapeVertices->p, shapeVertices->n)) tri__reverse(shapeVertices->p, shapeVertices->n);
    for (int i = 0; i < points.holeCount; i++)
        if (tri__is_clock_wise(points.holes[i].p, points.holes[i].n)) tri__reverse(points.holes[i].p, points.holes[i].n);
    int* faces = NULL;
    const int faceCount = tri__triangulate_shape(shapeVertices, points.holes, points.holeCount, &faces);
    /* shapeVertices = shapeVertices.concat( holes ) */
    for (int h = -1; h < points.holeCount; h++) {
        const D2Array* a = h < 0 ? shapeVertices : &points.holes[h];
        for (int i = 0; i < a->n; i++) {
            tri__fa_push(&b->vertices, (float)a->p[i].x); tri__fa_push(&b->vertices, (float)a->p[i].y); tri__fa_push(&b->vertices, 0);
            tri__fa_push(&b->normals, 0); tri__fa_push(&b->normals, 0); tri__fa_push(&b->normals, 1);
            tri__fa_push(&b->uvs, (float)a->p[i].x); tri__fa_push(&b->uvs, (float)a->p[i].y);   /* world uvs */
        }
    }
    for (int i = 0; i < faceCount * 3; i++) tri__ia_push(&b->indices, (uint32_t)faces[i] + indexOffset);
    free(faces);
    tri__shape_points_free(&points);
    return faceCount * 3;
}

static TriBufferGeometry* tri__shape_geometry(TriShape* const* shapes, int count, int curveSegments, bool array) {
    TriBufferGeometry* g = tri_buffer_geometry_new();
    g->type = "ShapeGeometry";
    TriGeometryBuilder b = { 0 };
    int groupStart = 0;
    for (int i = 0; i < count; i++) {
        if (!tri__path(shapes[i], "tri_shape_geometry_new")) continue;
        const int groupCount = tri__shape_geometry_add(&b, shapes[i], curveSegments);
        if (array) {
            tri_buffer_geometry_add_group(g, groupStart, groupCount, i);
            groupStart += groupCount;
        }
    }
    return tri__builder_finish(&b, g);
}

TriBufferGeometry* tri_shape_geometry_new(TriShape* shape, int curveSegments) {
    if (!shape) {
        /* new Shape( [ ( 0, 0.5 ), ( - 0.5, - 0.5 ), ( 0.5, - 0.5 ) ] ) */
        const TriVector2 pts[3] = { { 0, 0.5f }, { -0.5f, -0.5f }, { 0.5f, -0.5f } };
        TriShape* def = tri_shape_new_from_points(pts, 3);
        TriBufferGeometry* g = tri__shape_geometry(&def, 1, curveSegments, false);
        tri_path_dispose(def);
        return g;
    }
    return tri__shape_geometry(&shape, 1, curveSegments, false);
}

TriBufferGeometry* tri_shape_geometry_new_multi(TriShape* const* shapes, int count, int curveSegments) {
    return tri__shape_geometry(shapes, count, curveSegments, true);
}

/* -------------------------------------------------------------------------- */
/* ExtrudeGeometry                                                             */
/* -------------------------------------------------------------------------- */

TriExtrudeGeometryOptions tri_extrude_geometry_options(void) {
    TriExtrudeGeometryOptions o;
    o.curveSegments = 12;
    o.steps = 1;
    o.depth = 1;
    o.bevelEnabled = true;
    o.bevelThickness = 0.2;
    o.bevelSize = NAN;
    o.bevelOffset = 0;
    o.bevelSegments = 3;
    return o;
}

static void tri__merge_overlapping_points(D2Array* points) {
    const double THRESHOLD = 1e-10;
    const double THRESHOLD_SQ = THRESHOLD * THRESHOLD;
    if (points->n == 0) return;
    D2 prevPos = points->p[0];
    for (int i = 1; i <= points->n; i++) {
        const int currentIndex = i % points->n;
        const D2 currentPos = points->p[currentIndex];
        const double dx = currentPos.x - prevPos.x, dy = currentPos.y - prevPos.y;
        const double distSq = dx * dx + dy * dy;
        const double scalingFactorSqrt = fmax(fmax(fabs(currentPos.x), fabs(currentPos.y)), fmax(fabs(prevPos.x), fabs(prevPos.y)));
        const double thresholdSqScaled = THRESHOLD_SQ * scalingFactorSqrt * scalingFactorSqrt;
        if (distSq <= thresholdSqScaled) {
            memmove(&points->p[currentIndex], &points->p[currentIndex + 1], sizeof(D2) * (size_t)(points->n - currentIndex - 1));
            points->n--;
            i--;
            continue;
        }
        prevPos = currentPos;
    }
}

static D2 tri__bevel_vec(D2 inPt, D2 inPrev, D2 inNext) {
    double v_trans_x, v_trans_y, shrink_by;
    const double v_prev_x = inPt.x - inPrev.x, v_prev_y = inPt.y - inPrev.y;
    const double v_next_x = inNext.x - inPt.x, v_next_y = inNext.y - inPt.y;
    const double v_prev_lensq = (v_prev_x * v_prev_x + v_prev_y * v_prev_y);
    const double collinear0 = (v_prev_x * v_next_y - v_prev_y * v_next_x);
    if (fabs(collinear0) > DBL_EPSILON) {
        const double v_prev_len = sqrt(v_prev_lensq);
        const double v_next_len = sqrt(v_next_x * v_next_x + v_next_y * v_next_y);
        const double ptPrevShift_x = (inPrev.x - v_prev_y / v_prev_len);
        const double ptPrevShift_y = (inPrev.y + v_prev_x / v_prev_len);
        const double ptNextShift_x = (inNext.x - v_next_y / v_next_len);
        const double ptNextShift_y = (inNext.y + v_next_x / v_next_len);
        const double sf = ((ptNextShift_x - ptPrevShift_x) * v_next_y - (ptNextShift_y - ptPrevShift_y) * v_next_x) /
                          (v_prev_x * v_next_y - v_prev_y * v_next_x);
        v_trans_x = (ptPrevShift_x + v_prev_x * sf - inPt.x);
        v_trans_y = (ptPrevShift_y + v_prev_y * sf - inPt.y);
        const double v_trans_lensq = (v_trans_x * v_trans_x + v_trans_y * v_trans_y);
        if (v_trans_lensq <= 2) return (D2){ v_trans_x, v_trans_y };
        shrink_by = sqrt(v_trans_lensq / 2);
    } else {
        bool direction_eq = false;
        if (v_prev_x > DBL_EPSILON) {
            if (v_next_x > DBL_EPSILON) direction_eq = true;
        } else {
            if (v_prev_x < -DBL_EPSILON) {
                if (v_next_x < -DBL_EPSILON) direction_eq = true;
            } else {
                /* Math.sign( v_prev_y ) === Math.sign( v_next_y ) */
                const int a = v_prev_y > 0 ? 1 : (v_prev_y < 0 ? -1 : 0);
                const int b = v_next_y > 0 ? 1 : (v_next_y < 0 ? -1 : 0);
                if (a == b) direction_eq = true;
            }
        }
        if (direction_eq) {
            v_trans_x = -v_prev_y;
            v_trans_y = v_prev_x;
            shrink_by = sqrt(v_prev_lensq);
        } else {
            v_trans_x = v_prev_x;
            v_trans_y = v_prev_y;
            shrink_by = sqrt(v_prev_lensq / 2);
        }
    }
    return (D2){ v_trans_x / shrink_by, v_trans_y / shrink_by };
}

static D2 scalePt2(D2 pt, D2 vec, double size) { return (D2){ pt.x + vec.x * size, pt.y + vec.y * size }; }

typedef struct {
    TriFloatArray* verticesArray;
    TriFloatArray* uvArray;
    double* placeholder; int phLen, phCap;
} TriExtrudeCtx;

static void ex_v(TriExtrudeCtx* c, double x, double y, double z) {
    if (c->phLen + 3 > c->phCap) {
        c->phCap = c->phCap ? c->phCap * 2 : 192;
        c->placeholder = (double*)realloc(c->placeholder, sizeof(double) * (size_t)c->phCap);
        if (!c->placeholder) abort();
    }
    c->placeholder[c->phLen++] = x;
    c->placeholder[c->phLen++] = y;
    c->placeholder[c->phLen++] = z;
}

static void ex_add_vertex(TriExtrudeCtx* c, int index) {
    for (int k = 0; k < 3; k++) tri__fa_push(c->verticesArray, (float)c->placeholder[index * 3 + k]);
}

/* WorldUVGenerator reads verticesArray, which three.js keeps as a JS (double) array: use the
   placeholder values the vertices came from. */
static void ex_f3(TriExtrudeCtx* c, int a, int b, int cc) {
    ex_add_vertex(c, a); ex_add_vertex(c, b); ex_add_vertex(c, cc);
    const int idx[3] = { a, b, cc };
    for (int k = 0; k < 3; k++) {
        tri__fa_push(c->uvArray, (float)c->placeholder[idx[k] * 3]);
        tri__fa_push(c->uvArray, (float)c->placeholder[idx[k] * 3 + 1]);
    }
}

static void ex_f4(TriExtrudeCtx* c, int a, int b, int cc, int d) {
    ex_add_vertex(c, a); ex_add_vertex(c, b); ex_add_vertex(c, d);
    ex_add_vertex(c, b); ex_add_vertex(c, cc); ex_add_vertex(c, d);
    const double* P = c->placeholder;
    const double a_x = P[a * 3], a_y = P[a * 3 + 1], b_x = P[b * 3], b_y = P[b * 3 + 1];
    const int quad[4] = { a, b, cc, d };
    double uv[4][2];
    const bool useX = fabs(a_y - b_y) < fabs(a_x - b_x);
    for (int k = 0; k < 4; k++) {
        uv[k][0] = useX ? P[quad[k] * 3] : P[quad[k] * 3 + 1];
        uv[k][1] = 1 - P[quad[k] * 3 + 2];
    }
    const int order[6] = { 0, 1, 3, 1, 2, 3 };
    for (int k = 0; k < 6; k++) { tri__fa_push(c->uvArray, (float)uv[order[k]][0]); tri__fa_push(c->uvArray, (float)uv[order[k]][1]); }
}

static void tri__extrude_add_shape(TriBufferGeometry* g, TriFloatArray* verticesArray, TriFloatArray* uvArray,
                                   TriPath* shape, const TriExtrudeGeometryOptions* o) {
    TriExtrudeCtx ctx = { verticesArray, uvArray, NULL, 0, 0 };
    const int curveSegments = o->curveSegments;
    const int steps = o->steps;
    const double depth = o->depth;
    bool bevelEnabled = o->bevelEnabled;
    double bevelThickness = o->bevelThickness;
    double bevelSize = isnan(o->bevelSize) ? bevelThickness - 0.1 : o->bevelSize;
    double bevelOffset = o->bevelOffset;
    int bevelSegments = o->bevelSegments;
    if (!bevelEnabled) { bevelSegments = 0; bevelThickness = 0; bevelSize = 0; bevelOffset = 0; }

    TriShapePoints shapePoints;
    tri__extract_points(shape, curveSegments, &shapePoints);
    D2Array* contour = &shapePoints.shape;   /* "vertices" before the holes are appended */
    D2Array* holes = shapePoints.holes;
    const int numHoles = shapePoints.holeCount;
    const bool reverse = !tri__is_clock_wise(contour->p, contour->n);
    if (reverse) {
        tri__reverse(contour->p, contour->n);
        for (int h = 0; h < numHoles; h++)
            if (tri__is_clock_wise(holes[h].p, holes[h].n)) tri__reverse(holes[h].p, holes[h].n);
    }
    tri__merge_overlapping_points(contour);
    for (int h = 0; h < numHoles; h++) tri__merge_overlapping_points(&holes[h]);

    /* vertices = contour.concat( holes... ) */
    D2Array vertices = { 0 };
    for (int i = 0; i < contour->n; i++) d2_push(&vertices, contour->p[i]);
    for (int h = 0; h < numHoles; h++) for (int i = 0; i < holes[h].n; i++) d2_push(&vertices, holes[h].p[i]);
    const int vlen = vertices.n;

    D2* contourMovements = (D2*)malloc(sizeof(D2) * (size_t)(contour->n > 0 ? contour->n : 1));
    for (int i = 0, il = contour->n, j = il - 1, k = i + 1; i < il; i++, j++, k++) {
        if (j == il) j = 0;
        if (k == il) k = 0;
        contourMovements[i] = tri__bevel_vec(contour->p[i], contour->p[j], contour->p[k]);
    }
    D2** holesMovements = (D2**)malloc(sizeof(D2*) * (size_t)(numHoles > 0 ? numHoles : 1));
    D2Array verticesMovements = { 0 };
    for (int i = 0; i < contour->n; i++) d2_push(&verticesMovements, contourMovements[i]);
    for (int h = 0; h < numHoles; h++) {
        const D2Array* ahole = &holes[h];
        holesMovements[h] = (D2*)malloc(sizeof(D2) * (size_t)(ahole->n > 0 ? ahole->n : 1));
        for (int i = 0, il = ahole->n, j = il - 1, k = i + 1; i < il; i++, j++, k++) {
            if (j == il) j = 0;
            if (k == il) k = 0;
            holesMovements[h][i] = tri__bevel_vec(ahole->p[i], ahole->p[j], ahole->p[k]);
        }
        for (int i = 0; i < ahole->n; i++) d2_push(&verticesMovements, holesMovements[h][i]);
    }

    /* the contour/hole lengths as they are before triangulateShape can drop a duplicated end point */
    int* faces = NULL;
    int flen;
    if (bevelSegments == 0) {
        flen = tri__triangulate_shape(contour, holes, numHoles, &faces);
    } else {
        D2Array contracted = { 0 };
        D2Array* expanded = (D2Array*)tri__alloc(sizeof(D2Array) * (size_t)(numHoles > 0 ? numHoles : 1));
        for (int b = 0; b < bevelSegments; b++) {
            const double t = (double)b / bevelSegments;
            const double z = bevelThickness * cos(t * TRI_JS_PI / 2);
            const double bs = bevelSize * sin(t * TRI_JS_PI / 2) + bevelOffset;
            for (int i = 0; i < contour->n; i++) {
                const D2 vert = scalePt2(contour->p[i], contourMovements[i], bs);
                ex_v(&ctx, vert.x, vert.y, -z);
                if (t == 0) d2_push(&contracted, vert);
            }
            for (int h = 0; h < numHoles; h++) {
                for (int i = 0; i < holes[h].n; i++) {
                    const D2 vert = scalePt2(holes[h].p[i], holesMovements[h][i], bs);
                    ex_v(&ctx, vert.x, vert.y, -z);
                    if (t == 0) d2_push(&expanded[h], vert);
                }
            }
        }
        flen = tri__triangulate_shape(&contracted, expanded, numHoles, &faces);
        free(contracted.p);
        for (int h = 0; h < numHoles; h++) free(expanded[h].p);
        tri__free(expanded);
    }

    const double bs = bevelSize + bevelOffset;
    for (int s = 0; s <= steps; s++) {
        for (int i = 0; i < vlen; i++) {
            const D2 vert = bevelEnabled ? scalePt2(vertices.p[i], verticesMovements.p[i], bs) : vertices.p[i];
            ex_v(&ctx, vert.x, vert.y, s == 0 ? 0 : depth / steps * s);
        }
    }
    for (int b = bevelSegments - 1; b >= 0; b--) {
        const double t = (double)b / bevelSegments;
        const double z = bevelThickness * cos(t * TRI_JS_PI / 2);
        const double bsb = bevelSize * sin(t * TRI_JS_PI / 2) + bevelOffset;
        for (int i = 0; i < contour->n; i++) {
            const D2 vert = scalePt2(contour->p[i], contourMovements[i], bsb);
            ex_v(&ctx, vert.x, vert.y, depth + z);
        }
        for (int h = 0; h < numHoles; h++) {
            for (int i = 0; i < holes[h].n; i++) {
                const D2 vert = scalePt2(holes[h].p[i], holesMovements[h][i], bsb);
                ex_v(&ctx, vert.x, vert.y, depth + z);
            }
        }
    }

    /* buildLidFaces */
    {
        const int start = verticesArray->len / 3;
        if (bevelEnabled) {
            int offset = 0;
            for (int i = 0; i < flen; i++) ex_f3(&ctx, faces[i * 3 + 2] + offset, faces[i * 3 + 1] + offset, faces[i * 3] + offset);
            offset = vlen * (steps + bevelSegments * 2);
            for (int i = 0; i < flen; i++) ex_f3(&ctx, faces[i * 3] + offset, faces[i * 3 + 1] + offset, faces[i * 3 + 2] + offset);
        } else {
            for (int i = 0; i < flen; i++) ex_f3(&ctx, faces[i * 3 + 2], faces[i * 3 + 1], faces[i * 3]);
            for (int i = 0; i < flen; i++)
                ex_f3(&ctx, faces[i * 3] + vlen * steps, faces[i * 3 + 1] + vlen * steps, faces[i * 3 + 2] + vlen * steps);
        }
        tri_buffer_geometry_add_group(g, start, verticesArray->len / 3 - start, 0);
    }
    /* buildSideFaces */
    {
        const int start = verticesArray->len / 3;
        int layeroffset = 0;
        for (int h = -1; h < numHoles; h++) {
            const int n = h < 0 ? contour->n : holes[h].n;
            for (int i = n - 1; i >= 0; i--) {
                const int j = i;
                int k = i - 1;
                if (k < 0) k = n - 1;
                for (int s = 0, sl = (steps + bevelSegments * 2); s < sl; s++) {
                    const int slen1 = vlen * s, slen2 = vlen * (s + 1);
                    ex_f4(&ctx, layeroffset + j + slen1, layeroffset + k + slen1, layeroffset + k + slen2, layeroffset + j + slen2);
                }
            }
            layeroffset += n;
        }
        tri_buffer_geometry_add_group(g, start, verticesArray->len / 3 - start, 1);
    }

    free(faces);
    free(ctx.placeholder);
    free(vertices.p);
    free(verticesMovements.p);
    free(contourMovements);
    for (int h = 0; h < numHoles; h++) free(holesMovements[h]);
    free(holesMovements);
    tri__shape_points_free(&shapePoints);
}

TriBufferGeometry* tri_extrude_geometry_new_multi(TriShape* const* shapes, int count, const TriExtrudeGeometryOptions* options) {
    TriExtrudeGeometryOptions o = options ? *options : tri_extrude_geometry_options();
    TriBufferGeometry* g = tri_buffer_geometry_new();
    g->type = "ExtrudeGeometry";
    TriFloatArray verticesArray = { 0 }, uvArray = { 0 };
    for (int i = 0; i < count; i++)
        if (tri__path(shapes[i], "tri_extrude_geometry_new")) tri__extrude_add_shape(g, &verticesArray, &uvArray, shapes[i], &o);
    tri_buffer_geometry_set_attribute(g, "position", tri_buffer_attribute_new(verticesArray.data, verticesArray.len / 3, 3));
    tri_buffer_geometry_set_attribute(g, "uv", tri_buffer_attribute_new(uvArray.data, uvArray.len / 2, 2));
    free(verticesArray.data);
    free(uvArray.data);
    tri_buffer_geometry_compute_vertex_normals(g);
    return g;
}

TriBufferGeometry* tri_extrude_geometry_new(TriShape* shape, const TriExtrudeGeometryOptions* options) {
    if (!shape) {
        const TriVector2 pts[4] = { { 0.5f, 0.5f }, { -0.5f, 0.5f }, { -0.5f, -0.5f }, { 0.5f, -0.5f } };
        TriShape* def = tri_shape_new_from_points(pts, 4);
        TriBufferGeometry* g = tri_extrude_geometry_new_multi(&def, 1, options);
        tri_path_dispose(def);
        return g;
    }
    return tri_extrude_geometry_new_multi(&shape, 1, options);
}
