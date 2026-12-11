// Kernel AVX: travessia da BVH com 8 raios por vez.
// Compilado com /arch:AVX (ver CMakeLists.txt). NAO inclua outros cabecalhos aqui (ver PacketKernel.h).
#include <immintrin.h>
#include "model/PacketKernel.h"

namespace {

constexpr int STACK_SIZE = 64; // igual a BVH_STACK_SIZE (a construcao da BVH garante a profundidade)

struct Packet8 {
    __m256 ox, oy, oz, dx, dy, dz, ix, iy, iz;
};

inline Packet8 loadPacket(const float* r) {
    Packet8 p;
    p.ox = _mm256_loadu_ps(r + 0);  p.oy = _mm256_loadu_ps(r + 8);  p.oz = _mm256_loadu_ps(r + 16);
    p.dx = _mm256_loadu_ps(r + 24); p.dy = _mm256_loadu_ps(r + 32); p.dz = _mm256_loadu_ps(r + 40);
    p.ix = _mm256_loadu_ps(r + 48); p.iy = _mm256_loadu_ps(r + 56); p.iz = _mm256_loadu_ps(r + 64);
    return p;
}

inline float minf(float a, float b) { return b < a ? b : a; }

// Mesma formula de AABB::intersect / intersectBox4
inline int box8(const float* bmin, const float* bmax, const Packet8& p, __m256 tBest, __m256& tNearOut) {
    __m256 t0x = _mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(bmin[0]), p.ox), p.ix);
    __m256 t1x = _mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(bmax[0]), p.ox), p.ix);
    __m256 t0y = _mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(bmin[1]), p.oy), p.iy);
    __m256 t1y = _mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(bmax[1]), p.oy), p.iy);
    __m256 t0z = _mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(bmin[2]), p.oz), p.iz);
    __m256 t1z = _mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(bmax[2]), p.oz), p.iz);

    __m256 tNear = _mm256_max_ps(_mm256_max_ps(_mm256_min_ps(t0x, t1x), _mm256_min_ps(t0y, t1y)), _mm256_min_ps(t0z, t1z));
    __m256 tFar  = _mm256_min_ps(_mm256_min_ps(_mm256_max_ps(t0x, t1x), _mm256_max_ps(t0y, t1y)), _mm256_max_ps(t0z, t1z));

    __m256 ok = _mm256_and_ps(_mm256_cmp_ps(tNear, tFar, _CMP_LE_OQ), _mm256_cmp_ps(tFar, _mm256_setzero_ps(), _CMP_GT_OQ));
    ok = _mm256_and_ps(ok, _mm256_cmp_ps(tNear, tBest, _CMP_LE_OQ));
    tNearOut = tNear;
    return _mm256_movemask_ps(ok);
}

// Moller-Trumbore em 8 vias, mesma ordem de operacoes de intersectTriangle4 / Triangle::intersectBaricentric.
// Aceita 0.001 < t < tBest.
inline int tri8(const KTri& tr, const Packet8& p, __m256 tBest, __m256& tOut, __m256& uOut, __m256& vOut) {
    const __m256 e1x = _mm256_set1_ps(tr.e1[0]), e1y = _mm256_set1_ps(tr.e1[1]), e1z = _mm256_set1_ps(tr.e1[2]);
    const __m256 e2x = _mm256_set1_ps(tr.e2[0]), e2y = _mm256_set1_ps(tr.e2[1]), e2z = _mm256_set1_ps(tr.e2[2]);

    __m256 px = _mm256_sub_ps(_mm256_mul_ps(p.dy, e2z), _mm256_mul_ps(e2y, p.dz));
    __m256 py = _mm256_sub_ps(_mm256_mul_ps(p.dz, e2x), _mm256_mul_ps(e2z, p.dx));
    __m256 pz = _mm256_sub_ps(_mm256_mul_ps(p.dx, e2y), _mm256_mul_ps(e2x, p.dy));

    __m256 det = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(e1x, px), _mm256_mul_ps(e1y, py)), _mm256_mul_ps(e1z, pz));

    const __m256 absMask = _mm256_castsi256_ps(_mm256_set1_epi32(0x7fffffff));
    __m256 ok = _mm256_cmp_ps(_mm256_and_ps(det, absMask), _mm256_set1_ps(1e-6f), _CMP_GE_OQ);
    if (_mm256_movemask_ps(ok) == 0) return 0;

    __m256 invDet = _mm256_div_ps(_mm256_set1_ps(1.0f), det);

    __m256 tx = _mm256_sub_ps(p.ox, _mm256_set1_ps(tr.v0[0]));
    __m256 ty = _mm256_sub_ps(p.oy, _mm256_set1_ps(tr.v0[1]));
    __m256 tz = _mm256_sub_ps(p.oz, _mm256_set1_ps(tr.v0[2]));

    __m256 u = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(tx, px), _mm256_mul_ps(ty, py)), _mm256_mul_ps(tz, pz)), invDet);
    ok = _mm256_and_ps(ok, _mm256_and_ps(_mm256_cmp_ps(u, _mm256_setzero_ps(), _CMP_GE_OQ), _mm256_cmp_ps(u, _mm256_set1_ps(1.0f), _CMP_LE_OQ)));
    if (_mm256_movemask_ps(ok) == 0) return 0;

    __m256 qx = _mm256_sub_ps(_mm256_mul_ps(ty, e1z), _mm256_mul_ps(e1y, tz));
    __m256 qy = _mm256_sub_ps(_mm256_mul_ps(tz, e1x), _mm256_mul_ps(e1z, tx));
    __m256 qz = _mm256_sub_ps(_mm256_mul_ps(tx, e1y), _mm256_mul_ps(e1x, ty));

    __m256 v = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(p.dx, qx), _mm256_mul_ps(p.dy, qy)), _mm256_mul_ps(p.dz, qz)), invDet);
    ok = _mm256_and_ps(ok, _mm256_and_ps(_mm256_cmp_ps(v, _mm256_setzero_ps(), _CMP_GE_OQ), _mm256_cmp_ps(_mm256_add_ps(u, v), _mm256_set1_ps(1.0f), _CMP_LE_OQ)));

    __m256 t = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(e2x, qx), _mm256_mul_ps(e2y, qy)), _mm256_mul_ps(e2z, qz)), invDet);
    ok = _mm256_and_ps(ok, _mm256_and_ps(_mm256_cmp_ps(t, tBest, _CMP_LT_OQ), _mm256_cmp_ps(t, _mm256_set1_ps(0.001f), _CMP_GT_OQ)));

    tOut = t;
    uOut = u;
    vOut = v;
    return _mm256_movemask_ps(ok);
}

struct Entry { int node; int mask; };

// Empilha os filhos que algum raio atinge, o mais proximo por ultimo (sai primeiro).
inline void pushChildren(const KNode* nodes, const KNode& node, const Packet8& p, __m256 best, int mask,
                         Entry* stack, int& sp) {
    __m256 tnA, tnB;
    const int mA = box8(nodes[node.left].bmin, nodes[node.left].bmax, p, best, tnA) & mask;
    const int mB = box8(nodes[node.left + 1].bmin, nodes[node.left + 1].bmax, p, best, tnB) & mask;
    if (mA && mB) {
        alignas(32) float a[8], b[8];
        _mm256_store_ps(a, tnA);
        _mm256_store_ps(b, tnB);
        float minA = 3.402823466e+38f, minB = 3.402823466e+38f;
        for (int l = 0; l < 8; ++l) {
            if (mA & (1 << l)) minA = minf(minA, a[l]);
            if (mB & (1 << l)) minB = minf(minB, b[l]);
        }
        if (minA <= minB) { stack[sp++] = { node.left + 1, mB }; stack[sp++] = { node.left, mA }; }
        else              { stack[sp++] = { node.left, mA };     stack[sp++] = { node.left + 1, mB }; }
    }
    else if (mA) stack[sp++] = { node.left, mA };
    else if (mB) stack[sp++] = { node.left + 1, mB };
}

// Triangulos de uma malha sem transformacao (equivale a Mesh::intersectPacket)
void meshClosest(const KScene& s, const KItem& it, int itemIndex, const Packet8& p, int laneMask, KHits8& h) {
    const KNode* nodes = s.meshNodes + it.meshNode0;
    Entry stack[STACK_SIZE];
    int sp = 0;
    stack[sp++] = { 0, laneMask };

    while (sp > 0) {
        const Entry e = stack[--sp];
        const KNode& node = nodes[e.node];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                const int triIndex = it.triBase + i;
                __m256 t, u, v;
                const int m = tri8(s.tris[triIndex], p, _mm256_loadu_ps(h.t), t, u, v) & e.mask;
                if (!m) continue;
                alignas(32) float ts[8], us[8], vs[8];
                _mm256_store_ps(ts, t); _mm256_store_ps(us, u); _mm256_store_ps(vs, v);
                for (int l = 0; l < 8; ++l) {
                    if (m & (1 << l)) {
                        h.t[l] = ts[l];
                        h.item[l] = itemIndex;
                        h.tri[l] = triIndex;
                        h.u[l] = us[l];
                        h.v[l] = vs[l];
                    }
                }
            }
            continue;
        }
        pushChildren(nodes, node, p, _mm256_loadu_ps(h.t), e.mask, stack, sp);
    }
}

// Equivale a Mesh::occludedPacket
int meshOccluded(const KScene& s, const KItem& it, const Packet8& p, int laneMask, __m256 maxDist) {
    const KNode* nodes = s.meshNodes + it.meshNode0;
    Entry stack[STACK_SIZE];
    int sp = 0;
    stack[sp++] = { 0, laneMask };

    int blocked = 0;
    while (sp > 0) {
        const Entry e = stack[--sp];
        const int active = e.mask & ~blocked;
        if (!active) continue;
        const KNode& node = nodes[e.node];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                __m256 t, u, v;
                blocked |= tri8(s.tris[it.triBase + i], p, maxDist, t, u, v) & active;
                if ((laneMask & ~blocked) == 0) return blocked;
            }
            continue;
        }

        __m256 tn;
        const int mA = box8(nodes[node.left].bmin, nodes[node.left].bmax, p, maxDist, tn) & active;
        const int mB = box8(nodes[node.left + 1].bmin, nodes[node.left + 1].bmax, p, maxDist, tn) & active;
        if (mA) stack[sp++] = { node.left, mA };
        if (mB) stack[sp++] = { node.left + 1, mB };
    }
    return blocked;
}

} // namespace

void avxIntersectClosest8(const KScene& s, const float* rays, int laneMask,
                          KHits8& h, KClosestFn scalarFn, void* ctx) {
    if (laneMask == 0 || s.nodeCount == 0) return;
    const Packet8 p = loadPacket(rays);

    Entry stack[STACK_SIZE];
    int sp = 0;

    __m256 tn;
    const int rootMask = box8(s.nodes[0].bmin, s.nodes[0].bmax, p, _mm256_loadu_ps(h.t), tn) & laneMask;
    if (rootMask) stack[sp++] = { 0, rootMask };

    while (sp > 0) {
        const Entry e = stack[--sp];
        const KNode& node = s.nodes[e.node];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                const KItem& it = s.items[i];
                int m = e.mask;
                if (node.count > 1) m &= box8(it.bmin, it.bmax, p, _mm256_loadu_ps(h.t), tn);
                if (!m) continue;

                if (it.kind == KITEM_PACKET_MESH) {
                    meshClosest(s, it, i, p, m, h);
                }
                else {
                    for (int l = 0; l < 8; ++l)
                        if (m & (1 << l)) scalarFn(ctx, i, l);
                }
            }
            continue;
        }
        pushChildren(s.nodes, node, p, _mm256_loadu_ps(h.t), e.mask, stack, sp);
    }
}

int avxOccluded8(const KScene& s, const float* rays, int laneMask,
                 const float* maxDist, const void* const* ignore,
                 KBlocksFn scalarFn, void* ctx) {
    if (laneMask == 0 || s.nodeCount == 0) return 0;
    const Packet8 p = loadPacket(rays);
    const __m256 dist = _mm256_loadu_ps(maxDist);

    Entry stack[STACK_SIZE];
    int sp = 0;
    int blocked = 0;

    __m256 tn;
    const int rootMask = box8(s.nodes[0].bmin, s.nodes[0].bmax, p, dist, tn) & laneMask;
    if (rootMask) stack[sp++] = { 0, rootMask };

    while (sp > 0) {
        const Entry e = stack[--sp];
        const int active = e.mask & ~blocked;
        if (!active) continue;
        const KNode& node = s.nodes[e.node];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                const KItem& it = s.items[i];
                int m = active & ~blocked;
                // o objeto nao sombreia a si mesmo (cada raio tem o seu objeto de origem)
                for (int l = 0; l < 8; ++l)
                    if (it.ptr == ignore[l]) m &= ~(1 << l);
                if (m && node.count > 1) m &= box8(it.bmin, it.bmax, p, dist, tn);
                if (!m) continue;

                if (it.kind == KITEM_PACKET_MESH) {
                    blocked |= meshOccluded(s, it, p, m, dist);
                }
                else {
                    for (int l = 0; l < 8; ++l)
                        if ((m & (1 << l)) && scalarFn(ctx, i, l)) blocked |= 1 << l;
                }
                if ((laneMask & ~blocked) == 0) return blocked;
            }
            continue;
        }

        const int mA = box8(s.nodes[node.left].bmin, s.nodes[node.left].bmax, p, dist, tn) & active;
        const int mB = box8(s.nodes[node.left + 1].bmin, s.nodes[node.left + 1].bmax, p, dist, tn) & active;
        if (mA) stack[sp++] = { node.left, mA };
        if (mB) stack[sp++] = { node.left + 1, mB };
    }
    return blocked;
}
