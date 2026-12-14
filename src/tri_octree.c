/* tri_octree.c -- Capsule and Octree (three.js examples/jsm/math/Capsule.js, Octree.js) plus the
   bits of Box3 / Triangle / Plane / Line3 / Sphere / Ray they use, ported from three.js r187
   (MIT License, Copyright 2010-2026 three.js authors). Double precision inside, like JavaScript. */
#include "tri_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double x, y, z; } V3;

static V3 v3(double x, double y, double z) { V3 r = { x, y, z }; return r; }
static V3 vf(TriVector3 v) { return v3(v.x, v.y, v.z); }
static TriVector3 tv(V3 v) { return tri_vec3((float)v.x, (float)v.y, (float)v.z); }
static V3 vadd(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static V3 vsub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static V3 vmul(V3 a, double s) { return v3(a.x * s, a.y * s, a.z * s); }
static double vdot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 vcross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static double vlen(V3 a) { return sqrt(vdot(a, a)); }
static V3 vnorm(V3 a) { double l = vlen(a); return vmul(a, 1.0 / (l != 0 ? l : 1)); }   /* divideScalar(length || 1) */
static double vdist2(V3 a, V3 b) { V3 d = vsub(a, b); return vdot(d, d); }
static V3 vlerp(V3 a, V3 b, double t) { return v3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t); }

typedef struct { V3 min, max; } B3;
typedef struct { V3 a, b, c; } Tri;
typedef struct { V3 normal; double constant; } Pl;

static bool b3_empty(const B3* b) { return b->max.x < b->min.x || b->max.y < b->min.y || b->max.z < b->min.z; }
static V3 b3_center(const B3* b) { return b3_empty(b) ? v3(0, 0, 0) : vmul(vadd(b->min, b->max), 0.5); }

static B3 b3_from(TriBox3 b) { B3 r = { vf(b.min), vf(b.max) }; return r; }

/* Plane.setFromCoplanarPoints(a, b, c) */
static Pl tri_plane(const Tri* t) {
    Pl p;
    p.normal = vnorm(vcross(vsub(t->c, t->b), vsub(t->a, t->b)));
    p.constant = -vdot(t->a, p.normal);
    return p;
}
static double pl_dist(const Pl* p, V3 pt) { return vdot(p->normal, pt) + p->constant; }

/* Triangle.containsPoint via getBarycoord */
static bool tri_contains(const Tri* t, V3 p) {
    V3 v0 = vsub(t->c, t->a), v1 = vsub(t->b, t->a), v2 = vsub(p, t->a);
    double dot00 = vdot(v0, v0), dot01 = vdot(v0, v1), dot02 = vdot(v0, v2), dot11 = vdot(v1, v1), dot12 = vdot(v1, v2);
    double denom = dot00 * dot11 - dot01 * dot01;
    if (denom == 0) return false;
    double invDenom = 1 / denom;
    double u = (dot11 * dot02 - dot01 * dot12) * invDenom;
    double v = (dot00 * dot12 - dot01 * dot02) * invDenom;
    double x = 1 - u - v, y = v, z = u;
    (void)z;
    return x >= 0 && y >= 0 && (x + y) <= 1;
}

static bool sat_for_axes(const double* axes, int n, V3 v0, V3 v1, V3 v2, V3 extents) {
    for (int i = 0; i <= n - 3; i += 3) {
        V3 a = v3(axes[i], axes[i + 1], axes[i + 2]);
        double r = extents.x * fabs(a.x) + extents.y * fabs(a.y) + extents.z * fabs(a.z);
        double p0 = vdot(v0, a), p1 = vdot(v1, a), p2 = vdot(v2, a);
        if (fmax(-fmax(p0, fmax(p1, p2)), fmin(p0, fmin(p1, p2))) > r) return false;
    }
    return true;
}

/* Box3.intersectsTriangle */
static bool b3_intersects_triangle(const B3* box, const Tri* t) {
    if (b3_empty(box)) return false;
    V3 center = b3_center(box);
    V3 extents = vsub(box->max, center);
    V3 v0 = vsub(t->a, center), v1 = vsub(t->b, center), v2 = vsub(t->c, center);
    V3 f0 = vsub(v1, v0), f1 = vsub(v2, v1), f2 = vsub(v0, v2);
    double axes[27] = { 0, -f0.z, f0.y, 0, -f1.z, f1.y, 0, -f2.z, f2.y, f0.z, 0, -f0.x, f1.z, 0, -f1.x, f2.z, 0, -f2.x,
                        -f0.y, f0.x, 0, -f1.y, f1.x, 0, -f2.y, f2.x, 0 };
    if (!sat_for_axes(axes, 27, v0, v1, v2, extents)) return false;
    double ax2[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if (!sat_for_axes(ax2, 9, v0, v1, v2, extents)) return false;
    V3 n = vcross(f0, f1);
    double ax3[3] = { n.x, n.y, n.z };
    return sat_for_axes(ax3, 3, v0, v1, v2, extents);
}

static bool b3_intersects_box(const B3* a, const B3* b) {
    return !(b->max.x < a->min.x || b->min.x > a->max.x || b->max.y < a->min.y || b->min.y > a->max.y ||
             b->max.z < a->min.z || b->min.z > a->max.z);
}

/* Sphere.intersectsBox -> box.intersectsSphere */
static bool sphere_intersects_box(V3 c, double r, const B3* box) {
    V3 cl = v3(fmax(box->min.x, fmin(box->max.x, c.x)), fmax(box->min.y, fmin(box->max.y, c.y)), fmax(box->min.z, fmin(box->max.z, c.z)));
    return vdist2(cl, c) <= r * r;
}

/* Line3.closestPointToPoint(point, clampToLine = true) */
static V3 line_closest(V3 start, V3 end, V3 point) {
    V3 startP = vsub(point, start), startEnd = vsub(end, start);
    double t = vdot(startEnd, startP) / vdot(startEnd, startEnd);
    t = fmax(0, fmin(1, t));
    return vadd(vmul(startEnd, t), start);
}

#define EPS 1e-10

static void line_line_closest(V3 l1s, V3 l1e, V3 l2s, V3 l2e, V3* target1, V3* target2) {
    V3 r = vsub(l1e, l1s), s = vsub(l2e, l2s), w = vsub(l2s, l1s);
    double a = vdot(r, s), b = vdot(r, r), c = vdot(s, s), d = vdot(s, w), e = vdot(r, w);
    double t1, t2;
    double divisor = b * c - a * a;
    if (fabs(divisor) < EPS) {
        double d1 = -d / c, d2 = (a - d) / c;
        t1 = (fabs(d1 - 0.5) < fabs(d2 - 0.5)) ? 0 : 1;
    } else {
        t1 = (e * c - d * a) / divisor;
    }
    t1 = fmax(0, fmin(1, t1));
    t2 = (t1 * a - d) / c;
    if (t2 < 0 || t2 > 1) {
        t2 = fmax(0, fmin(1, t2));
        if (b > EPS) t1 = fmax(0, fmin(1, (t2 * a + e) / b));
    }
    *target1 = vadd(vmul(r, t1), l1s);
    *target2 = vadd(vmul(s, t2), l2s);
}

/* Capsule.intersectsBox */
static bool check_aabb_axis(double p1x, double p1y, double p2x, double p2y, double minx, double maxx, double miny, double maxy, double radius) {
    return (minx - p1x < radius || minx - p2x < radius) && (p1x - maxx < radius || p2x - maxx < radius) &&
           (miny - p1y < radius || miny - p2y < radius) && (p1y - maxy < radius || p2y - maxy < radius);
}
static bool capsule_intersects_box(V3 s, V3 e, double radius, const B3* box) {
    return check_aabb_axis(s.x, s.y, e.x, e.y, box->min.x, box->max.x, box->min.y, box->max.y, radius) &&
           check_aabb_axis(s.x, s.z, e.x, e.z, box->min.x, box->max.x, box->min.z, box->max.z, radius) &&
           check_aabb_axis(s.y, s.z, e.y, e.z, box->min.y, box->max.y, box->min.z, box->max.z, radius);
}

/* -------------------------------------------------------------------------- */
/* Public Capsule / Sphere helpers                                             */
/* -------------------------------------------------------------------------- */

TriCapsule tri_capsule(TriVector3 start, TriVector3 end, float radius) { TriCapsule c = { start, end, radius }; return c; }
TriVector3 tri_capsule_get_center(TriCapsule c) {
    return tri_vec3((c.end.x + c.start.x) * 0.5f, (c.end.y + c.start.y) * 0.5f, (c.end.z + c.start.z) * 0.5f);
}
void tri_capsule_translate(TriCapsule* c, TriVector3 v) { c->start = tri_vec3_add(c->start, v); c->end = tri_vec3_add(c->end, v); }
bool tri_capsule_intersects_box(TriCapsule c, TriBox3 box) {
    B3 b = b3_from(box);
    return capsule_intersects_box(vf(c.start), vf(c.end), c.radius, &b);
}
TriSphere tri_sphere(TriVector3 center, float radius) { TriSphere s = { center, radius }; return s; }

/* -------------------------------------------------------------------------- */
/* Octree                                                                      */
/* -------------------------------------------------------------------------- */

typedef struct TriOctreeNode {
    B3 box;
    bool hasBox;
    struct TriOctreeNode** subTrees; int subTreeCount;
    int* triangles; int triangleCount, triangleCap;
} TriOctreeNode;

struct TriOctreeInternal {
    Tri* tris; int triCount, triCap;
    TriOctreeNode* root;
    B3 bounds;
    unsigned* stamp; unsigned stampValue;   /* dedup for get*Triangles (keeps first-seen order like indexOf) */
    int* found; int foundCount, foundCap;
};

static void node_push(TriOctreeNode* n, int t) {
    if (n->triangleCount == n->triangleCap) {
        n->triangleCap = n->triangleCap ? n->triangleCap * 2 : 16;
        n->triangles = (int*)realloc(n->triangles, sizeof(int) * (size_t)n->triangleCap);
        if (!n->triangles) abort();
    }
    n->triangles[n->triangleCount++] = t;
}

static void node_free(TriOctreeNode* n) {
    if (!n) return;
    for (int i = 0; i < n->subTreeCount; i++) node_free(n->subTrees[i]);
    free(n->subTrees);
    free(n->triangles);
    free(n);
}

static TriOctreeNode* node_new(void) { return (TriOctreeNode*)calloc(1, sizeof(TriOctreeNode)); }

static void node_split(TriOctree* o, TriOctreeNode* n, int level) {
    if (!n->hasBox) return;
    TriOctreeNode* subTrees[8];
    V3 halfsize = vmul(vsub(n->box.max, n->box.min), 0.5);
    int k = 0;
    for (int x = 0; x < 2; x++)
        for (int y = 0; y < 2; y++)
            for (int z = 0; z < 2; z++) {
                TriOctreeNode* s = node_new();
                s->hasBox = true;
                s->box.min = vadd(n->box.min, v3(x * halfsize.x, y * halfsize.y, z * halfsize.z));
                s->box.max = vadd(s->box.min, halfsize);
                subTrees[k++] = s;
            }
    /* while ( triangle = this.triangles.pop() ) */
    while (n->triangleCount > 0) {
        int t = n->triangles[--n->triangleCount];
        for (int i = 0; i < 8; i++)
            if (b3_intersects_triangle(&subTrees[i]->box, &o->_internal->tris[t])) node_push(subTrees[i], t);
    }
    for (int i = 0; i < 8; i++) {
        int len = subTrees[i]->triangleCount;
        if (len > o->trianglesPerLeaf && level < o->maxLevel) node_split(o, subTrees[i], level + 1);
        if (len != 0) {
            n->subTrees = (TriOctreeNode**)realloc(n->subTrees, sizeof(TriOctreeNode*) * (size_t)(n->subTreeCount + 1));
            n->subTrees[n->subTreeCount++] = subTrees[i];
        } else {
            node_free(subTrees[i]);
        }
    }
}

TriOctree* tri_octree_new(void) {
    TriOctree* o = (TriOctree*)tri__alloc(sizeof(TriOctree));
    o->_internal = (struct TriOctreeInternal*)tri__alloc(sizeof(struct TriOctreeInternal));
    o->trianglesPerLeaf = 8;
    o->maxLevel = 16;
    tri_octree_clear(o);
    return o;
}

void tri_octree_add_triangle(TriOctree* o, TriVector3 a, TriVector3 b, TriVector3 c) {
    struct TriOctreeInternal* in = o->_internal;
    Tri t = { vf(a), vf(b), vf(c) };
    if (in->triCount == in->triCap) {
        in->triCap = in->triCap ? in->triCap * 2 : 256;
        in->tris = (Tri*)realloc(in->tris, sizeof(Tri) * (size_t)in->triCap);
        if (!in->tris) abort();
    }
    in->bounds.min.x = fmin(in->bounds.min.x, fmin(t.a.x, fmin(t.b.x, t.c.x)));
    in->bounds.min.y = fmin(in->bounds.min.y, fmin(t.a.y, fmin(t.b.y, t.c.y)));
    in->bounds.min.z = fmin(in->bounds.min.z, fmin(t.a.z, fmin(t.b.z, t.c.z)));
    in->bounds.max.x = fmax(in->bounds.max.x, fmax(t.a.x, fmax(t.b.x, t.c.x)));
    in->bounds.max.y = fmax(in->bounds.max.y, fmax(t.a.y, fmax(t.b.y, t.c.y)));
    in->bounds.max.z = fmax(in->bounds.max.z, fmax(t.a.z, fmax(t.b.z, t.c.z)));
    in->tris[in->triCount] = t;
    node_push(in->root, in->triCount);
    in->triCount++;
}

void tri_octree_build(TriOctree* o) {
    struct TriOctreeInternal* in = o->_internal;
    /* calcBox */
    in->root->box = in->bounds;
    in->root->box.min.x -= 0.01;
    in->root->box.min.y -= 0.01;
    in->root->box.min.z -= 0.01;
    in->root->hasBox = true;
    node_split(o, in->root, 0);
    free(in->stamp);
    in->stamp = (unsigned*)calloc((size_t)(in->triCount > 0 ? in->triCount : 1), sizeof(unsigned));
    in->stampValue = 0;
    o->box.min = tv(in->root->box.min);
    o->box.max = tv(in->root->box.max);
    o->triangleCount = in->triCount;
}

static void octree_traverse_mesh(TriObject3D* obj, void* user) {
    TriOctree* o = (TriOctree*)user;
    if (obj->objectType != TRI_MESH && obj->objectType != TRI_SKINNED_MESH && obj->objectType != TRI_INSTANCED_MESH) return;
    TriMesh* mesh = (TriMesh*)obj;
    if (!mesh->geometry) return;
    TriBufferGeometry* geometry = mesh->geometry;
    bool isTemp = false;
    if (geometry->index) { geometry = tri_buffer_geometry_to_non_indexed(geometry); isTemp = true; }
    TriBufferAttribute* pos = tri_buffer_geometry_get_attribute(geometry, "position");
    if (pos && pos->arrayType == TRI_FLOAT32 && pos->itemSize >= 3) {
        const float* p = (const float*)pos->array;
        for (int i = 0; i + 2 < pos->count; i += 3) {
            TriVector3 v[3];
            for (int k = 0; k < 3; k++) {
                const float* q = p + (size_t)(i + k) * (size_t)pos->itemSize;
                v[k] = tri_vec3_apply_matrix4(tri_vec3(q[0], q[1], q[2]), &obj->matrixWorld);
            }
            tri_octree_add_triangle(o, v[0], v[1], v[2]);
        }
    }
    if (isTemp) tri_buffer_geometry_dispose(geometry);
}

void tri_octree_from_graph_node(TriOctree* o, void* group) {
    TriObject3D* g = tri__as_object3d(group, "tri_octree_from_graph_node");
    if (!g) return;
    tri_object3d_update_world_matrix(g, true, true);
    tri_object3d_traverse(g, octree_traverse_mesh, o);
    tri_octree_build(o);
}

void tri_octree_clear(TriOctree* o) {
    struct TriOctreeInternal* in = o->_internal;
    node_free(in->root);
    in->root = node_new();
    in->triCount = 0;
    in->bounds.min = v3(INFINITY, INFINITY, INFINITY);
    in->bounds.max = v3(-INFINITY, -INFINITY, -INFINITY);
    o->triangleCount = 0;
    o->box = tri_box3();
}

void tri_octree_dispose(TriOctree* o) {
    if (!o) return;
    struct TriOctreeInternal* in = o->_internal;
    node_free(in->root);
    free(in->tris);
    free(in->stamp);
    free(in->found);
    tri__free(in);
    tri__free(o);
}

/* ---- queries ---- */

typedef bool (*TriNodeTest)(const B3* box, const void* shape);

static void found_reset(struct TriOctreeInternal* in) {
    in->foundCount = 0;
    if (++in->stampValue == 0) { memset(in->stamp, 0, sizeof(unsigned) * (size_t)(in->triCount > 0 ? in->triCount : 1)); in->stampValue = 1; }
}

static void collect(struct TriOctreeInternal* in, const TriOctreeNode* n, TriNodeTest test, const void* shape) {
    for (int i = 0; i < n->subTreeCount; i++) {
        const TriOctreeNode* s = n->subTrees[i];
        if (!test(&s->box, shape)) continue;
        if (s->triangleCount > 0) {
            for (int j = 0; j < s->triangleCount; j++) {
                int t = s->triangles[j];
                if (in->stamp[t] == in->stampValue) continue;
                in->stamp[t] = in->stampValue;
                if (in->foundCount == in->foundCap) {
                    in->foundCap = in->foundCap ? in->foundCap * 2 : 64;
                    in->found = (int*)realloc(in->found, sizeof(int) * (size_t)in->foundCap);
                    if (!in->found) abort();
                }
                in->found[in->foundCount++] = t;
            }
        } else {
            collect(in, s, test, shape);
        }
    }
}

typedef struct { V3 start, end; double radius; } Cap;
typedef struct { V3 center; double radius; } Sph;
typedef struct { V3 origin, direction; } Ry;

static bool test_capsule(const B3* b, const void* s) { const Cap* c = (const Cap*)s; return capsule_intersects_box(c->start, c->end, c->radius, b); }
static bool test_sphere(const B3* b, const void* s) { const Sph* c = (const Sph*)s; return sphere_intersects_box(c->center, c->radius, b); }
static bool test_box(const B3* b, const void* s) { return b3_intersects_box((const B3*)s, b); }

/* Ray.intersectBox != null */
static bool ray_box(const Ry* r, const B3* box) {
    double tmin, tmax, tymin, tymax, tzmin, tzmax;
    const double invdirx = 1 / r->direction.x, invdiry = 1 / r->direction.y, invdirz = 1 / r->direction.z;
    const V3 o = r->origin;
    if (invdirx >= 0) { tmin = (box->min.x - o.x) * invdirx; tmax = (box->max.x - o.x) * invdirx; }
    else { tmin = (box->max.x - o.x) * invdirx; tmax = (box->min.x - o.x) * invdirx; }
    if (invdiry >= 0) { tymin = (box->min.y - o.y) * invdiry; tymax = (box->max.y - o.y) * invdiry; }
    else { tymin = (box->max.y - o.y) * invdiry; tymax = (box->min.y - o.y) * invdiry; }
    if ((tmin > tymax) || (tymin > tmax)) return false;
    if (tymin > tmin || isnan(tmin)) tmin = tymin;
    if (tymax < tmax || isnan(tmax)) tmax = tymax;
    if (invdirz >= 0) { tzmin = (box->min.z - o.z) * invdirz; tzmax = (box->max.z - o.z) * invdirz; }
    else { tzmin = (box->max.z - o.z) * invdirz; tzmax = (box->min.z - o.z) * invdirz; }
    if ((tmin > tzmax) || (tzmin > tmax)) return false;
    if (tzmin > tmin || tmin != tmin) tmin = tzmin;
    if (tzmax < tmax || tmax != tmax) tmax = tzmax;
    if (tmax < 0) return false;
    return true;
}
static bool test_ray(const B3* b, const void* s) { return ray_box((const Ry*)s, b); }

/* Ray.intersectTriangle (watertight, r187) */
static bool ray_triangle(const Ry* r, V3 a, V3 b, V3 c, bool backfaceCulling, V3* target) {
    const V3 o = r->origin, d = r->direction;
    const double dx = d.x, dy = d.y, dz = d.z;
    const double aox = a.x - o.x, aoy = a.y - o.y, aoz = a.z - o.z;
    const double box = b.x - o.x, boy = b.y - o.y, boz = b.z - o.z;
    const double cox = c.x - o.x, coy = c.y - o.y, coz = c.z - o.z;
    const double adx = fabs(dx), ady = fabs(dy), adz = fabs(dz);
    double dkx, dky, dkz, akx, aky, akz, bkx, bky, bkz, ckx, cky, ckz;
    if (adx >= ady && adx >= adz) {
        dkz = dx; akz = aox; bkz = box; ckz = cox;
        if (dx >= 0) { dkx = dy; dky = dz; akx = aoy; aky = aoz; bkx = boy; bky = boz; ckx = coy; cky = coz; }
        else { dkx = dz; dky = dy; akx = aoz; aky = aoy; bkx = boz; bky = boy; ckx = coz; cky = coy; }
    } else if (ady >= adz) {
        dkz = dy; akz = aoy; bkz = boy; ckz = coy;
        if (dy >= 0) { dkx = dz; dky = dx; akx = aoz; aky = aox; bkx = boz; bky = box; ckx = coz; cky = cox; }
        else { dkx = dx; dky = dz; akx = aox; aky = aoz; bkx = box; bky = boz; ckx = cox; cky = coz; }
    } else {
        dkz = dz; akz = aoz; bkz = boz; ckz = coz;
        if (dz >= 0) { dkx = dx; dky = dy; akx = aox; aky = aoy; bkx = box; bky = boy; ckx = cox; cky = coy; }
        else { dkx = dy; dky = dx; akx = aoy; aky = aox; bkx = boy; bky = box; ckx = coy; cky = cox; }
    }
    if (dkz == 0) return false;
    const double sx = dkx / dkz, sy = dky / dkz, sz = 1 / dkz;
    const double ax = akx - sx * akz, ay = aky - sy * akz;
    const double bx = bkx - sx * bkz, by = bky - sy * bkz;
    const double cx = ckx - sx * ckz, cy = cky - sy * ckz;
    const double u = cx * by - cy * bx, v = ax * cy - ay * cx, w = bx * ay - by * ax;
    if (backfaceCulling) {
        if (u < 0 || v < 0 || w < 0) return false;
    } else {
        if ((u < 0 || v < 0 || w < 0) && (u > 0 || v > 0 || w > 0)) return false;
    }
    const double det = u + v + w;
    if (det == 0) return false;
    const double tScaled = sz * (u * akz + v * bkz + w * ckz);
    if (det > 0 ? tScaled < 0 : tScaled > 0) return false;
    *target = vadd(o, vmul(d, tScaled / det));
    return true;
}

typedef struct { bool hit; V3 normal, point; double depth; } Hit;

static Hit triangle_capsule(const Cap* capsule, const Tri* t) {
    Hit h = { 0 };
    Pl plane = tri_plane(t);
    const double d1 = pl_dist(&plane, capsule->start) - capsule->radius;
    const double d2 = pl_dist(&plane, capsule->end) - capsule->radius;
    if ((d1 > 0 && d2 > 0) || (d1 < -capsule->radius && d2 < -capsule->radius)) return h;
    const double delta = fabs(d1 / (fabs(d1) + fabs(d2)));
    V3 intersectPoint = vlerp(capsule->start, capsule->end, delta);
    if (tri_contains(t, intersectPoint)) {
        h.hit = true; h.normal = plane.normal; h.point = intersectPoint; h.depth = fabs(fmin(d1, d2));
        return h;
    }
    const double r2 = capsule->radius * capsule->radius;
    const V3 lines[3][2] = { { t->a, t->b }, { t->b, t->c }, { t->c, t->a } };
    for (int i = 0; i < 3; i++) {
        V3 p1, p2;
        line_line_closest(capsule->start, capsule->end, lines[i][0], lines[i][1], &p1, &p2);
        if (vdist2(p1, p2) < r2) {
            h.hit = true;
            h.normal = vnorm(vsub(p1, p2));
            h.point = p2;
            h.depth = capsule->radius - sqrt(vdist2(p1, p2));
            return h;
        }
    }
    return h;
}

static Hit triangle_sphere(const Sph* sphere, const Tri* t) {
    Hit h = { 0 };
    Pl plane = tri_plane(t);
    if (!(fabs(pl_dist(&plane, sphere->center)) <= sphere->radius)) return h;   /* sphere.intersectsPlane */
    const double r2 = sphere->radius * sphere->radius;
    V3 plainPoint = vsub(sphere->center, vmul(plane.normal, pl_dist(&plane, sphere->center)));
    if (tri_contains(t, sphere->center)) {
        h.hit = true; h.normal = plane.normal; h.point = plainPoint;
        h.depth = fabs(pl_dist(&plane, sphere->center) - sphere->radius);
        return h;
    }
    const V3 lines[3][2] = { { t->a, t->b }, { t->b, t->c }, { t->c, t->a } };
    for (int i = 0; i < 3; i++) {
        V3 v2 = line_closest(lines[i][0], lines[i][1], plainPoint);
        double d = vdist2(v2, sphere->center);
        if (d < r2) {
            h.hit = true;
            h.normal = vnorm(vsub(sphere->center, v2));
            h.point = v2;
            h.depth = sphere->radius - sqrt(d);
            return h;
        }
    }
    return h;
}

static Hit triangle_box(const B3* box, const Tri* t) {
    Hit h = { 0 };
    if (fmax(t->a.x, fmax(t->b.x, t->c.x)) < box->min.x || fmin(t->a.x, fmin(t->b.x, t->c.x)) > box->max.x ||
        fmax(t->a.y, fmax(t->b.y, t->c.y)) < box->min.y || fmin(t->a.y, fmin(t->b.y, t->c.y)) > box->max.y ||
        fmax(t->a.z, fmax(t->b.z, t->c.z)) < box->min.z || fmin(t->a.z, fmin(t->b.z, t->c.z)) > box->max.z) return h;
    if (!b3_intersects_triangle(box, t)) return h;
    Pl plane = tri_plane(t);
    V3 v1 = v3(plane.normal.x > 0 ? box->min.x : box->max.x, plane.normal.y > 0 ? box->min.y : box->max.y,
               plane.normal.z > 0 ? box->min.z : box->max.z);
    const double distance = pl_dist(&plane, v1);
    h.hit = true;
    h.depth = -distance;
    h.normal = plane.normal;
    h.point = vadd(v1, vmul(plane.normal, -distance));
    return h;
}

static TriOctreeResult result_from(V3 moved, V3 original, bool hit) {
    TriOctreeResult r = { 0 };
    if (!hit) return r;
    V3 collisionVector = vsub(moved, original);
    r.hit = true;
    r.depth = (float)vlen(collisionVector);
    r.normal = tv(vnorm(collisionVector));
    return r;
}

TriOctreeResult tri_octree_capsule_intersect(TriOctree* o, TriCapsule capsule) {
    struct TriOctreeInternal* in = o->_internal;
    Cap c = { vf(capsule.start), vf(capsule.end), capsule.radius };
    const Cap original = c;
    found_reset(in);
    collect(in, in->root, test_capsule, &c);
    bool hit = false;
    for (int i = 0; i < in->foundCount; i++) {
        Hit h = triangle_capsule(&c, &in->tris[in->found[i]]);
        if (h.hit) {
            hit = true;
            V3 d = vmul(h.normal, h.depth);
            c.start = vadd(c.start, d);
            c.end = vadd(c.end, d);
        }
    }
    return result_from(vmul(vadd(c.end, c.start), 0.5), vmul(vadd(original.end, original.start), 0.5), hit);
}

TriOctreeResult tri_octree_sphere_intersect(TriOctree* o, TriSphere sphere) {
    struct TriOctreeInternal* in = o->_internal;
    Sph s = { vf(sphere.center), sphere.radius };
    const Sph original = s;
    found_reset(in);
    collect(in, in->root, test_sphere, &original);
    bool hit = false;
    for (int i = 0; i < in->foundCount; i++) {
        Hit h = triangle_sphere(&s, &in->tris[in->found[i]]);
        if (h.hit) {
            hit = true;
            s.center = vadd(s.center, vmul(h.normal, h.depth));
        }
    }
    return result_from(s.center, original.center, hit);
}

TriOctreeResult tri_octree_box_intersect(TriOctree* o, TriBox3 box) {
    struct TriOctreeInternal* in = o->_internal;
    B3 b = b3_from(box);
    const B3 original = b;
    found_reset(in);
    collect(in, in->root, test_box, &original);
    bool hit = false;
    for (int i = 0; i < in->foundCount; i++) {
        Hit h = triangle_box(&b, &in->tris[in->found[i]]);
        if (h.hit) {
            hit = true;
            V3 d = vmul(h.normal, h.depth);
            b.min = vadd(b.min, d);
            b.max = vadd(b.max, d);
        }
    }
    return result_from(b3_center(&b), b3_center(&original), hit);
}

TriOctreeRayResult tri_octree_ray_intersect(TriOctree* o, TriVector3 origin, TriVector3 direction) {
    struct TriOctreeInternal* in = o->_internal;
    Ry r = { vf(origin), vf(direction) };
    found_reset(in);
    collect(in, in->root, test_ray, &r);
    TriOctreeRayResult res = { 0 };
    double distance = 1e100;
    V3 position = { 0, 0, 0 };
    int triangle = -1;
    for (int i = 0; i < in->foundCount; i++) {
        const Tri* t = &in->tris[in->found[i]];
        V3 p;
        if (ray_triangle(&r, t->a, t->b, t->c, true, &p)) {
            double newdistance = vlen(vsub(p, r.origin));
            if (distance > newdistance) {
                /* three.js: position = result.sub( ray.origin ).clone().add( ray.origin ) */
                position = vadd(vsub(p, r.origin), r.origin);
                distance = newdistance;
                triangle = in->found[i];
            }
        }
    }
    if (distance < 1e100) {
        res.hit = true;
        res.distance = (float)distance;
        res.position = tv(position);
        res.triangle = triangle;
    }
    return res;
}

bool tri_octree_get_triangle(const TriOctree* o, int index, TriVector3* a, TriVector3* b, TriVector3* c) {
    const struct TriOctreeInternal* in = o->_internal;
    if (index < 0 || index >= in->triCount) return false;
    *a = tv(in->tris[index].a);
    *b = tv(in->tris[index].b);
    *c = tv(in->tris[index].c);
    return true;
}

static void leaf_boxes(const TriOctreeNode* n, TriBox3* out, int* count, int max) {
    for (int i = 0; i < n->subTreeCount; i++) {
        if (*count < max) {
            out[*count].min = tv(n->subTrees[i]->box.min);
            out[*count].max = tv(n->subTrees[i]->box.max);
        }
        (*count)++;
        leaf_boxes(n->subTrees[i], out, count, max);
    }
}

int tri_octree_get_boxes(const TriOctree* o, TriBox3* boxes, int max) {
    int count = 0;
    leaf_boxes(o->_internal->root, boxes, &count, max);
    return count;
}

/* -------------------------------------------------------------------------- */
/* OctreeHelper (examples/jsm/helpers/OctreeHelper.js)                         */
/* -------------------------------------------------------------------------- */

static TriBufferGeometry* tri__octree_helper_geometry(const TriOctree* octree) {
    int count = tri_octree_get_boxes(octree, NULL, 0);
    TriBox3* boxes = (TriBox3*)tri__alloc(sizeof(TriBox3) * (size_t)(count > 0 ? count : 1));
    tri_octree_get_boxes(octree, boxes, count);
    float* v = (float*)tri__alloc(sizeof(float) * 72 * (size_t)(count > 0 ? count : 1));
    float* p = v;
#define TRI__PUSH(x, y, z) (*p++ = (x), *p++ = (y), *p++ = (z))
    for (int i = 0; i < count; i++) {
        TriVector3 mn = boxes[i].min, mx = boxes[i].max;
        TRI__PUSH(mx.x, mx.y, mx.z); TRI__PUSH(mn.x, mx.y, mx.z); /* 0, 1 */
        TRI__PUSH(mn.x, mx.y, mx.z); TRI__PUSH(mn.x, mn.y, mx.z); /* 1, 2 */
        TRI__PUSH(mn.x, mn.y, mx.z); TRI__PUSH(mx.x, mn.y, mx.z); /* 2, 3 */
        TRI__PUSH(mx.x, mn.y, mx.z); TRI__PUSH(mx.x, mx.y, mx.z); /* 3, 0 */

        TRI__PUSH(mx.x, mx.y, mn.z); TRI__PUSH(mn.x, mx.y, mn.z); /* 4, 5 */
        TRI__PUSH(mn.x, mx.y, mn.z); TRI__PUSH(mn.x, mn.y, mn.z); /* 5, 6 */
        TRI__PUSH(mn.x, mn.y, mn.z); TRI__PUSH(mx.x, mn.y, mn.z); /* 6, 7 */
        TRI__PUSH(mx.x, mn.y, mn.z); TRI__PUSH(mx.x, mx.y, mn.z); /* 7, 4 */

        TRI__PUSH(mx.x, mx.y, mx.z); TRI__PUSH(mx.x, mx.y, mn.z); /* 0, 4 */
        TRI__PUSH(mn.x, mx.y, mx.z); TRI__PUSH(mn.x, mx.y, mn.z); /* 1, 5 */
        TRI__PUSH(mn.x, mn.y, mx.z); TRI__PUSH(mn.x, mn.y, mn.z); /* 2, 6 */
        TRI__PUSH(mx.x, mn.y, mx.z); TRI__PUSH(mx.x, mn.y, mn.z); /* 3, 7 */
    }
#undef TRI__PUSH
    TriBufferGeometry* g = tri_buffer_geometry_new();
    tri_buffer_geometry_set_attribute(g, "position", tri_buffer_attribute_new(v, count * 24, 3));
    tri__free(v);
    tri__free(boxes);
    return g;
}

TriLineSegments* tri_octree_helper_new(TriOctree* octree, uint32_t color) {
    TriLineBasicMaterial* material = tri_line_basic_material_new();
    material->color = tri_color_hex(color);
    material->toneMapped = false;
    return tri_line_segments_new(tri__octree_helper_geometry(octree), material);
}

void tri_octree_helper_update(TriLineSegments* helper, TriOctree* octree) {
    tri_buffer_geometry_dispose(helper->geometry);
    helper->geometry = tri__octree_helper_geometry(octree);
}

void tri_octree_helper_dispose(TriLineSegments* helper) {
    tri_buffer_geometry_dispose(helper->geometry);
    tri_material_dispose(helper->material);
    helper->geometry = NULL;
    helper->material = NULL;
}
