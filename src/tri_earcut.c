/* tri_earcut.c -- polygon triangulation, a C port of mapbox/earcut v3.0.2 as bundled by
   three.js r187 (src/extras/lib/earcut.js).
   earcut: ISC License, Copyright (c) 2016-2024 Mapbox. See THIRD_PARTY_NOTICES.md.
   Behaviour (including the order of the output triangles) matches the JavaScript. */
#include "tri_internal.h"
#include <math.h>
#include <stdlib.h>

typedef struct TriEarNode {
    int i;                      /* vertex index in coordinates array */
    double x, y;                /* vertex coordinates */
    struct TriEarNode *prev, *next;   /* previous and next vertex nodes in a polygon ring */
    int32_t z;                  /* z-order curve value */
    struct TriEarNode *prevZ, *nextZ; /* previous and next nodes in z-order */
    bool steiner;               /* indicates whether this is a steiner point */
} TriEarNode;

typedef struct {
    TriEarNode** blocks;
    int blockCount, used;
    int* triangles; int triCount, triCap;
} TriEarcut;

#define TRI_EAR_BLOCK 256

static TriEarNode* createNode(TriEarcut* e, int i, double x, double y) {
    if (e->blockCount == 0 || e->used == TRI_EAR_BLOCK) {
        e->blocks = (TriEarNode**)realloc(e->blocks, sizeof(TriEarNode*) * (size_t)(e->blockCount + 1));
        e->blocks[e->blockCount++] = (TriEarNode*)malloc(sizeof(TriEarNode) * TRI_EAR_BLOCK);
        e->used = 0;
    }
    TriEarNode* p = &e->blocks[e->blockCount - 1][e->used++];
    p->i = i; p->x = x; p->y = y;
    p->prev = p->next = NULL;
    p->z = 0;
    p->prevZ = p->nextZ = NULL;
    p->steiner = false;
    return p;
}

static void pushTri(TriEarcut* e, int a, int b, int c) {
    if (e->triCount + 3 > e->triCap) {
        e->triCap = e->triCap ? e->triCap * 2 : 96;
        e->triangles = (int*)realloc(e->triangles, sizeof(int) * (size_t)e->triCap);
    }
    e->triangles[e->triCount++] = a;
    e->triangles[e->triCount++] = b;
    e->triangles[e->triCount++] = c;
}

static double signedArea(const double* data, int start, int end, int dim) {
    double sum = 0;
    for (int i = start, j = end - dim; i < end; i += dim) {
        sum += (data[j] - data[i]) * (data[i + 1] + data[j + 1]);
        j = i;
    }
    return sum;
}

static double area(const TriEarNode* p, const TriEarNode* q, const TriEarNode* r) {
    return (q->y - p->y) * (r->x - q->x) - (q->x - p->x) * (r->y - q->y);
}

static bool equals(const TriEarNode* p1, const TriEarNode* p2) { return p1->x == p2->x && p1->y == p2->y; }

static TriEarNode* insertNode(TriEarcut* e, int i, double x, double y, TriEarNode* last) {
    TriEarNode* p = createNode(e, i, x, y);
    if (!last) {
        p->prev = p;
        p->next = p;
    } else {
        p->next = last->next;
        p->prev = last;
        last->next->prev = p;
        last->next = p;
    }
    return p;
}

static void removeNode(TriEarNode* p) {
    p->next->prev = p->prev;
    p->prev->next = p->next;
    if (p->prevZ) p->prevZ->nextZ = p->nextZ;
    if (p->nextZ) p->nextZ->prevZ = p->prevZ;
}

static TriEarNode* linkedList(TriEarcut* e, const double* data, int start, int end, int dim, bool clockwise) {
    TriEarNode* last = NULL;
    if (clockwise == (signedArea(data, start, end, dim) > 0)) {
        for (int i = start; i < end; i += dim) last = insertNode(e, i / dim, data[i], data[i + 1], last);
    } else {
        for (int i = end - dim; i >= start; i -= dim) last = insertNode(e, i / dim, data[i], data[i + 1], last);
    }
    if (last && equals(last, last->next)) {
        removeNode(last);
        last = last->next;
    }
    return last;
}

static TriEarNode* filterPoints(TriEarNode* start, TriEarNode* end) {
    if (!start) return start;
    if (!end) end = start;
    TriEarNode* p = start;
    bool again;
    do {
        again = false;
        if (!p->steiner && (equals(p, p->next) || area(p->prev, p, p->next) == 0)) {
            removeNode(p);
            p = end = p->prev;
            if (p == p->next) break;
            again = true;
        } else {
            p = p->next;
        }
    } while (again || p != end);
    return end;
}

/* JavaScript's `v | 0` (ToInt32) for the finite values earcut produces */
static int32_t toInt32(double v) {
    if (!isfinite(v)) return 0;
    double t = trunc(v);
    double m = fmod(t, 4294967296.0);
    if (m < 0) m += 4294967296.0;
    uint32_t u = (uint32_t)m;
    return (int32_t)u;
}

static int32_t zOrder(double xd, double yd, double minX, double minY, double invSize) {
    uint32_t x = (uint32_t)toInt32((xd - minX) * invSize);
    uint32_t y = (uint32_t)toInt32((yd - minY) * invSize);
    x = (x | (x << 8)) & 0x00FF00FFu;
    x = (x | (x << 4)) & 0x0F0F0F0Fu;
    x = (x | (x << 2)) & 0x33333333u;
    x = (x | (x << 1)) & 0x55555555u;
    y = (y | (y << 8)) & 0x00FF00FFu;
    y = (y | (y << 4)) & 0x0F0F0F0Fu;
    y = (y | (y << 2)) & 0x33333333u;
    y = (y | (y << 1)) & 0x55555555u;
    return (int32_t)(x | (y << 1));
}

static bool pointInTriangle(double ax, double ay, double bx, double by, double cx, double cy, double px, double py) {
    return (cx - px) * (ay - py) >= (ax - px) * (cy - py) &&
           (ax - px) * (by - py) >= (bx - px) * (ay - py) &&
           (bx - px) * (cy - py) >= (cx - px) * (by - py);
}

static bool pointInTriangleExceptFirst(double ax, double ay, double bx, double by, double cx, double cy, double px, double py) {
    return !(ax == px && ay == py) && pointInTriangle(ax, ay, bx, by, cx, cy, px, py);
}

static bool isEar(TriEarNode* ear) {
    const TriEarNode *a = ear->prev, *b = ear, *c = ear->next;
    if (area(a, b, c) >= 0) return false; /* reflex, can't be an ear */
    const double ax = a->x, bx = b->x, cx = c->x, ay = a->y, by = b->y, cy = c->y;
    const double x0 = fmin(ax, fmin(bx, cx)), y0 = fmin(ay, fmin(by, cy));
    const double x1 = fmax(ax, fmax(bx, cx)), y1 = fmax(ay, fmax(by, cy));
    const TriEarNode* p = c->next;
    while (p != a) {
        if (p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 &&
            pointInTriangleExceptFirst(ax, ay, bx, by, cx, cy, p->x, p->y) &&
            area(p->prev, p, p->next) >= 0) return false;
        p = p->next;
    }
    return true;
}

static bool isEarHashed(TriEarNode* ear, double minX, double minY, double invSize) {
    const TriEarNode *a = ear->prev, *b = ear, *c = ear->next;
    if (area(a, b, c) >= 0) return false;
    const double ax = a->x, bx = b->x, cx = c->x, ay = a->y, by = b->y, cy = c->y;
    const double x0 = fmin(ax, fmin(bx, cx)), y0 = fmin(ay, fmin(by, cy));
    const double x1 = fmax(ax, fmax(bx, cx)), y1 = fmax(ay, fmax(by, cy));
    const int32_t minZ = zOrder(x0, y0, minX, minY, invSize), maxZ = zOrder(x1, y1, minX, minY, invSize);
    const TriEarNode *p = ear->prevZ, *n = ear->nextZ;
    while (p && p->z >= minZ && n && n->z <= maxZ) {
        if (p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 && p != a && p != c &&
            pointInTriangleExceptFirst(ax, ay, bx, by, cx, cy, p->x, p->y) && area(p->prev, p, p->next) >= 0) return false;
        p = p->prevZ;
        if (n->x >= x0 && n->x <= x1 && n->y >= y0 && n->y <= y1 && n != a && n != c &&
            pointInTriangleExceptFirst(ax, ay, bx, by, cx, cy, n->x, n->y) && area(n->prev, n, n->next) >= 0) return false;
        n = n->nextZ;
    }
    while (p && p->z >= minZ) {
        if (p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 && p != a && p != c &&
            pointInTriangleExceptFirst(ax, ay, bx, by, cx, cy, p->x, p->y) && area(p->prev, p, p->next) >= 0) return false;
        p = p->prevZ;
    }
    while (n && n->z <= maxZ) {
        if (n->x >= x0 && n->x <= x1 && n->y >= y0 && n->y <= y1 && n != a && n != c &&
            pointInTriangleExceptFirst(ax, ay, bx, by, cx, cy, n->x, n->y) && area(n->prev, n, n->next) >= 0) return false;
        n = n->nextZ;
    }
    return true;
}

static int sign(double num) { return num > 0 ? 1 : num < 0 ? -1 : 0; }

static bool onSegment(const TriEarNode* p, const TriEarNode* q, const TriEarNode* r) {
    return q->x <= fmax(p->x, r->x) && q->x >= fmin(p->x, r->x) && q->y <= fmax(p->y, r->y) && q->y >= fmin(p->y, r->y);
}

static bool intersects(const TriEarNode* p1, const TriEarNode* q1, const TriEarNode* p2, const TriEarNode* q2) {
    const int o1 = sign(area(p1, q1, p2)), o2 = sign(area(p1, q1, q2));
    const int o3 = sign(area(p2, q2, p1)), o4 = sign(area(p2, q2, q1));
    if (o1 != o2 && o3 != o4) return true;
    if (o1 == 0 && onSegment(p1, p2, q1)) return true;
    if (o2 == 0 && onSegment(p1, q2, q1)) return true;
    if (o3 == 0 && onSegment(p2, p1, q2)) return true;
    if (o4 == 0 && onSegment(p2, q1, q2)) return true;
    return false;
}

static bool intersectsPolygon(const TriEarNode* a, const TriEarNode* b) {
    const TriEarNode* p = a;
    do {
        if (p->i != a->i && p->next->i != a->i && p->i != b->i && p->next->i != b->i && intersects(p, p->next, a, b)) return true;
        p = p->next;
    } while (p != a);
    return false;
}

static bool locallyInside(const TriEarNode* a, const TriEarNode* b) {
    return area(a->prev, a, a->next) < 0 ?
        area(a, b, a->next) >= 0 && area(a, a->prev, b) >= 0 :
        area(a, b, a->prev) < 0 || area(a, a->next, b) < 0;
}

static bool middleInside(const TriEarNode* a, const TriEarNode* b) {
    const TriEarNode* p = a;
    bool inside = false;
    const double px = (a->x + b->x) / 2, py = (a->y + b->y) / 2;
    do {
        if (((p->y > py) != (p->next->y > py)) && p->next->y != p->y &&
            (px < (p->next->x - p->x) * (py - p->y) / (p->next->y - p->y) + p->x))
            inside = !inside;
        p = p->next;
    } while (p != a);
    return inside;
}

static bool isValidDiagonal(const TriEarNode* a, const TriEarNode* b) {
    return a->next->i != b->i && a->prev->i != b->i && !intersectsPolygon(a, b) &&
           ((locallyInside(a, b) && locallyInside(b, a) && middleInside(a, b) &&
             (area(a->prev, a, b->prev) != 0 || area(a, b->prev, b) != 0)) ||
            (equals(a, b) && area(a->prev, a, a->next) > 0 && area(b->prev, b, b->next) > 0));
}

static TriEarNode* splitPolygon(TriEarcut* e, TriEarNode* a, TriEarNode* b) {
    TriEarNode* a2 = createNode(e, a->i, a->x, a->y);
    TriEarNode* b2 = createNode(e, b->i, b->x, b->y);
    TriEarNode* an = a->next;
    TriEarNode* bp = b->prev;
    a->next = b;
    b->prev = a;
    a2->next = an;
    an->prev = a2;
    b2->next = a2;
    a2->prev = b2;
    bp->next = b2;
    b2->prev = bp;
    return b2;
}

static TriEarNode* sortLinked(TriEarNode* list) {
    int numMerges;
    int inSize = 1;
    do {
        TriEarNode* p = list;
        TriEarNode* e;
        list = NULL;
        TriEarNode* tail = NULL;
        numMerges = 0;
        while (p) {
            numMerges++;
            TriEarNode* q = p;
            int pSize = 0;
            for (int i = 0; i < inSize; i++) {
                pSize++;
                q = q->nextZ;
                if (!q) break;
            }
            int qSize = inSize;
            while (pSize > 0 || (qSize > 0 && q)) {
                if (pSize != 0 && (qSize == 0 || !q || p->z <= q->z)) {
                    e = p; p = p->nextZ; pSize--;
                } else {
                    e = q; q = q->nextZ; qSize--;
                }
                if (tail) tail->nextZ = e;
                else list = e;
                e->prevZ = tail;
                tail = e;
            }
            p = q;
        }
        tail->nextZ = NULL;
        inSize *= 2;
    } while (numMerges > 1);
    return list;
}

static void indexCurve(TriEarNode* start, double minX, double minY, double invSize) {
    TriEarNode* p = start;
    do {
        if (p->z == 0) p->z = zOrder(p->x, p->y, minX, minY, invSize);
        p->prevZ = p->prev;
        p->nextZ = p->next;
        p = p->next;
    } while (p != start);
    p->prevZ->nextZ = NULL;
    p->prevZ = NULL;
    sortLinked(p);
}

static TriEarNode* cureLocalIntersections(TriEarcut* e, TriEarNode* start) {
    TriEarNode* p = start;
    do {
        TriEarNode *a = p->prev, *b = p->next->next;
        if (!equals(a, b) && intersects(a, p, p->next, b) && locallyInside(a, b) && locallyInside(b, a)) {
            pushTri(e, a->i, p->i, b->i);
            removeNode(p);
            removeNode(p->next);
            p = start = b;
        }
        p = p->next;
    } while (p != start);
    return filterPoints(p, NULL);
}

static void earcutLinked(TriEarcut* e, TriEarNode* ear, int dim, double minX, double minY, double invSize, int pass);

static void splitEarcut(TriEarcut* e, TriEarNode* start, int dim, double minX, double minY, double invSize) {
    TriEarNode* a = start;
    do {
        TriEarNode* b = a->next->next;
        while (b != a->prev) {
            if (a->i != b->i && isValidDiagonal(a, b)) {
                TriEarNode* c = splitPolygon(e, a, b);
                a = filterPoints(a, a->next);
                c = filterPoints(c, c->next);
                earcutLinked(e, a, dim, minX, minY, invSize, 0);
                earcutLinked(e, c, dim, minX, minY, invSize, 0);
                return;
            }
            b = b->next;
        }
        a = a->next;
    } while (a != start);
}

static void earcutLinked(TriEarcut* e, TriEarNode* ear, int dim, double minX, double minY, double invSize, int pass) {
    if (!ear) return;
    if (!pass && invSize != 0) indexCurve(ear, minX, minY, invSize);
    TriEarNode* stop = ear;
    while (ear->prev != ear->next) {
        TriEarNode* prev = ear->prev;
        TriEarNode* next = ear->next;
        if (invSize != 0 ? isEarHashed(ear, minX, minY, invSize) : isEar(ear)) {
            pushTri(e, prev->i, ear->i, next->i);
            removeNode(ear);
            ear = next->next;
            stop = next->next;
            continue;
        }
        ear = next;
        if (ear == stop) {
            if (!pass) {
                earcutLinked(e, filterPoints(ear, NULL), dim, minX, minY, invSize, 1);
            } else if (pass == 1) {
                ear = cureLocalIntersections(e, filterPoints(ear, NULL));
                earcutLinked(e, ear, dim, minX, minY, invSize, 2);
            } else if (pass == 2) {
                splitEarcut(e, ear, dim, minX, minY, invSize);
            }
            break;
        }
    }
}

static TriEarNode* getLeftmost(TriEarNode* start) {
    TriEarNode *p = start, *leftmost = start;
    do {
        if (p->x < leftmost->x || (p->x == leftmost->x && p->y < leftmost->y)) leftmost = p;
        p = p->next;
    } while (p != start);
    return leftmost;
}

static double compareXYSlope(const TriEarNode* a, const TriEarNode* b) {
    double result = a->x - b->x;
    if (result == 0) {
        result = a->y - b->y;
        if (result == 0) {
            const double aSlope = (a->next->y - a->y) / (a->next->x - a->x);
            const double bSlope = (b->next->y - b->y) / (b->next->x - b->x);
            result = aSlope - bSlope;
        }
    }
    return result;
}

static bool sectorContainsSector(const TriEarNode* m, const TriEarNode* p) {
    return area(m->prev, m, p->prev) < 0 && area(p->next, m, m->next) < 0;
}

static TriEarNode* findHoleBridge(TriEarNode* hole, TriEarNode* outerNode) {
    TriEarNode* p = outerNode;
    const double hx = hole->x, hy = hole->y;
    double qx = -INFINITY;
    TriEarNode* m = NULL;
    if (equals(hole, p)) return p;
    do {
        if (equals(hole, p->next)) return p->next;
        else if (hy <= p->y && hy >= p->next->y && p->next->y != p->y) {
            const double x = p->x + (hy - p->y) * (p->next->x - p->x) / (p->next->y - p->y);
            if (x <= hx && x > qx) {
                qx = x;
                m = p->x < p->next->x ? p : p->next;
                if (x == hx) return m;
            }
        }
        p = p->next;
    } while (p != outerNode);
    if (!m) return NULL;
    TriEarNode* stop = m;
    const double mx = m->x, my = m->y;
    double tanMin = INFINITY;
    p = m;
    do {
        if (hx >= p->x && p->x >= mx && hx != p->x &&
            pointInTriangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, p->x, p->y)) {
            const double tan = fabs(hy - p->y) / (hx - p->x);
            if (locallyInside(p, hole) &&
                (tan < tanMin || (tan == tanMin && (p->x > m->x || (p->x == m->x && sectorContainsSector(m, p)))))) {
                m = p;
                tanMin = tan;
            }
        }
        p = p->next;
    } while (p != stop);
    return m;
}

static TriEarNode* eliminateHole(TriEarcut* e, TriEarNode* hole, TriEarNode* outerNode) {
    TriEarNode* bridge = findHoleBridge(hole, outerNode);
    if (!bridge) return outerNode;
    TriEarNode* bridgeReverse = splitPolygon(e, bridge, hole);
    filterPoints(bridgeReverse, bridgeReverse->next);
    return filterPoints(bridge, bridge->next);
}

static TriEarNode* eliminateHoles(TriEarcut* e, const double* data, int dataLen, const int* holeIndices, int holeCount,
                                  TriEarNode* outerNode, int dim) {
    TriEarNode** queue = (TriEarNode**)malloc(sizeof(TriEarNode*) * (size_t)holeCount);
    int n = 0;
    for (int i = 0; i < holeCount; i++) {
        const int start = holeIndices[i] * dim;
        const int end = i < holeCount - 1 ? holeIndices[i + 1] * dim : dataLen;
        TriEarNode* list = linkedList(e, data, start, end, dim, false);
        if (!list) continue;   /* JS would throw on an empty hole; skip it */
        if (list == list->next) list->steiner = true;
        queue[n++] = getLeftmost(list);
    }
    /* queue.sort(compareXYSlope): stable, like Array.prototype.sort */
    for (int i = 1; i < n; i++) {
        TriEarNode* key = queue[i];
        int j = i - 1;
        while (j >= 0 && compareXYSlope(queue[j], key) > 0) { queue[j + 1] = queue[j]; j--; }
        queue[j + 1] = key;
    }
    for (int i = 0; i < n; i++) outerNode = eliminateHole(e, queue[i], outerNode);
    free(queue);
    return outerNode;
}

int tri__earcut(const double* data, int dataLen, const int* holeIndices, int holeCount, int** trianglesOut) {
    const int dim = 2;
    TriEarcut e = { 0 };
    const bool hasHoles = holeIndices && holeCount > 0;
    const int outerLen = hasHoles ? holeIndices[0] * dim : dataLen;
    TriEarNode* outerNode = linkedList(&e, data, 0, outerLen, dim, true);
    if (outerNode && outerNode->next != outerNode->prev) {
        double minX = 0, minY = 0, invSize = 0;
        if (hasHoles) outerNode = eliminateHoles(&e, data, dataLen, holeIndices, holeCount, outerNode, dim);
        /* if the shape is not too simple, we'll use z-order curve hash later; calculate polygon bbox */
        if (dataLen > 80 * dim) {
            minX = data[0];
            minY = data[1];
            double maxX = minX, maxY = minY;
            for (int i = dim; i < outerLen; i += dim) {
                const double x = data[i], y = data[i + 1];
                if (x < minX) minX = x;
                if (y < minY) minY = y;
                if (x > maxX) maxX = x;
                if (y > maxY) maxY = y;
            }
            invSize = fmax(maxX - minX, maxY - minY);
            invSize = invSize != 0 ? 32767 / invSize : 0;
        }
        earcutLinked(&e, outerNode, dim, minX, minY, invSize, 0);
    }
    for (int i = 0; i < e.blockCount; i++) free(e.blocks[i]);
    free(e.blocks);
    *trianglesOut = e.triangles;
    return e.triCount;
}
