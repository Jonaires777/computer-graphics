#include "model/SceneBVH.h"
#include <algorithm>

void SceneBVH::build(const std::vector<ObjectCache>& objects) {
    std::vector<ObjectCache> finite;
    planes.clear();
    for (const auto& o : objects) {
        if (o.isPlane) planes.push_back(o);
        else finite.push_back(o);
    }

    std::vector<AABB> boxes;
    boxes.reserve(finite.size());
    for (const auto& o : finite) boxes.push_back(o.box);

    std::vector<int> order;
    buildBVH(boxes, nodes, order);

    items.clear();
    items.reserve(finite.size());
    for (int idx : order) items.push_back(finite[idx]);

    // --- Copias planas para o kernel AVX ---
    auto toKNode = [](const BVHNode& n) {
        KNode k;
        k.bmin[0] = n.box.min.x; k.bmin[1] = n.box.min.y; k.bmin[2] = n.box.min.z;
        k.bmax[0] = n.box.max.x; k.bmax[1] = n.box.max.y; k.bmax[2] = n.box.max.z;
        k.left = n.left;
        k.count = n.count;
        return k;
    };

    kNodes.clear(); kItems.clear(); kMeshNodes.clear(); kTris.clear(); kTriPtrs.clear();
    for (const auto& n : nodes) kNodes.push_back(toKNode(n));

    for (const auto& o : items) {
        KItem it;
        it.bmin[0] = o.box.min.x; it.bmin[1] = o.box.min.y; it.bmin[2] = o.box.min.z;
        it.bmax[0] = o.box.max.x; it.bmax[1] = o.box.max.y; it.bmax[2] = o.box.max.z;
        it.ptr = o.ptr;
        it.kind = KITEM_SCALAR;
        it.meshNode0 = 0;
        it.triBase = 0;

        const Mesh* mesh = o.isMesh ? static_cast<const Mesh*>(o.ptr) : nullptr;
        if (mesh && mesh->isIdentity && !mesh->bvh.empty()) {
            it.kind = KITEM_PACKET_MESH;
            it.meshNode0 = static_cast<int>(kMeshNodes.size());
            it.triBase = static_cast<int>(kTris.size());
            for (const auto& n : mesh->bvh) kMeshNodes.push_back(toKNode(n));
            for (const auto& tri : mesh->triangles) {
                // mesmos valores usados por Mesh::intersectPacket
                KTri k;
                k.v0[0] = tri.v0.position.x; k.v0[1] = tri.v0.position.y; k.v0[2] = tri.v0.position.z;
                k.e1[0] = tri.e1.x; k.e1[1] = tri.e1.y; k.e1[2] = tri.e1.z;
                k.e2[0] = tri.e2.x; k.e2[1] = tri.e2.y; k.e2[2] = tri.e2.z;
                kTris.push_back(k);
                kTriPtrs.push_back(&tri);
            }
        }
        kItems.push_back(it);
    }

    kScene.nodes = kNodes.data();
    kScene.nodeCount = static_cast<int>(kNodes.size());
    kScene.items = kItems.data();
    kScene.meshNodes = kMeshNodes.data();
    kScene.tris = kTris.data();
}

namespace {

// Testa um objeto e atualiza 'hit' se ele for o mais proximo ate agora.
inline void testClosest(const ObjectCache& item, const Ray& ray, SceneHit& hit) {
    if (item.isMesh) {
        HitRecord h;
        h.t = hit.t; // so aceita triangulos mais proximos que o melhor acerto atual
        if (static_cast<const Mesh*>(item.ptr)->intersectWithHitRecord(ray, h) && h.t < hit.t) {
            hit.t = h.t;
            hit.item = &item;
            hit.meshHit = h;
        }
    }
    else {
        float t;
        if (item.ptr->intersect(ray, t) && t < hit.t) {
            hit.t = t;
            hit.item = &item;
            hit.meshHit = HitRecord();
            hit.meshHit.t = t;
        }
    }
}

inline bool blocks(const ObjectCache& item, const Ray& ray, float maxDist) {
    if (item.isMesh) {
        return static_cast<const Mesh*>(item.ptr)->intersectAny(ray, maxDist);
    }
    float t;
    return item.ptr->intersect(ray, t) && t > 0.001f && t < maxDist;
}

} // namespace

bool SceneBVH::intersectClosest(const Ray& ray, SceneHit& hit) const {
    for (const auto& p : planes) testClosest(p, ray, hit);
    if (nodes.empty()) return hit.item != nullptr;

    struct Entry { int node; float tNear; };
    Entry stack[BVH_STACK_SIZE];
    int sp = 0;

    float tNear, tFar;
    if (nodes[0].box.intersect(ray, tNear, tFar)) stack[sp++] = { 0, tNear };

    while (sp > 0) {
        const Entry e = stack[--sp];
        if (e.tNear > hit.t) continue; // caixa comeca depois do melhor acerto: nada aqui e mais proximo
        const BVHNode& node = nodes[e.node];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                // com 1 objeto na folha a caixa do no e a do proprio objeto (ja testada)
                if (node.count > 1 && !(items[i].box.intersect(ray, tNear, tFar) && tNear <= hit.t)) continue;
                testClosest(items[i], ray, hit);
            }
            continue;
        }

        float tA, tB;
        const bool hitA = nodes[node.left].box.intersect(ray, tA, tFar) && tA <= hit.t;
        const bool hitB = nodes[node.left + 1].box.intersect(ray, tB, tFar) && tB <= hit.t;
        if (hitA && hitB) {
            if (tA <= tB) { stack[sp++] = { node.left + 1, tB }; stack[sp++] = { node.left, tA }; }
            else          { stack[sp++] = { node.left, tA };     stack[sp++] = { node.left + 1, tB }; }
        }
        else if (hitA) stack[sp++] = { node.left, tA };
        else if (hitB) stack[sp++] = { node.left + 1, tB };
    }
    return hit.item != nullptr;
}

void SceneBVH::intersectClosest4(const Ray rays[4], int laneMask, SceneHit hits[4]) const {
    if (laneMask == 0) return;

    for (const auto& p : planes)
        for (int l = 0; l < 4; ++l)
            if (laneMask & (1 << l)) testClosest(p, rays[l], hits[l]);
    if (nodes.empty()) return;

    const RayPacket4 packet(rays);
    alignas(16) float tBest[4];
    // raios inativos ficam com tBest = -1: nenhuma caixa ou triangulo passa no teste para eles
    for (int l = 0; l < 4; ++l) tBest[l] = (laneMask & (1 << l)) ? hits[l].t : -1.0f;

    struct Entry { int node; int mask; };
    Entry stack[BVH_STACK_SIZE];
    int sp = 0;

    __m128 tn;
    int rootMask = intersectBox4(nodes[0].box, packet, _mm_load_ps(tBest), tn) & laneMask;
    if (rootMask) stack[sp++] = { 0, rootMask };

    while (sp > 0) {
        const Entry e = stack[--sp];
        const BVHNode& node = nodes[e.node];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                const ObjectCache& item = items[i];
                int m = e.mask;
                // com 1 objeto na folha a caixa do no e a do proprio objeto (ja testada)
                if (node.count > 1) m &= intersectBox4(item.box, packet, _mm_load_ps(tBest), tn);
                if (!m) continue;

                const bool packetMesh = item.isMesh && item.ptr->isIdentity;
                if (packetMesh) {
                    HitRecord meshHits[4];
                    int hm = static_cast<const Mesh*>(item.ptr)->intersectPacket(packet, m, tBest, meshHits);
                    for (int l = 0; l < 4; ++l) {
                        if (hm & (1 << l)) {
                            hits[l].t = meshHits[l].t;
                            hits[l].item = &item;
                            hits[l].meshHit = meshHits[l];
                        }
                    }
                }
                else {
                    // objetos analiticos e malhas com transformacao: caminho escalar, raio a raio
                    for (int l = 0; l < 4; ++l) {
                        if (m & (1 << l)) {
                            testClosest(item, rays[l], hits[l]);
                            tBest[l] = hits[l].t;
                        }
                    }
                }
            }
            continue;
        }

        const __m128 best = _mm_load_ps(tBest);
        __m128 tnA, tnB;
        const int mA = intersectBox4(nodes[node.left].box, packet, best, tnA) & e.mask;
        const int mB = intersectBox4(nodes[node.left + 1].box, packet, best, tnB) & e.mask;
        if (mA && mB) {
            alignas(16) float a[4], b[4];
            _mm_store_ps(a, tnA); _mm_store_ps(b, tnB);
            float minA = FLT_MAX, minB = FLT_MAX;
            for (int l = 0; l < 4; ++l) {
                if (mA & (1 << l)) minA = std::min(minA, a[l]);
                if (mB & (1 << l)) minB = std::min(minB, b[l]);
            }
            if (minA <= minB) { stack[sp++] = { node.left + 1, mB }; stack[sp++] = { node.left, mA }; }
            else              { stack[sp++] = { node.left, mA };     stack[sp++] = { node.left + 1, mB }; }
        }
        else if (mA) stack[sp++] = { node.left, mA };
        else if (mB) stack[sp++] = { node.left + 1, mB };
    }
}

int SceneBVH::occluded4(const Ray rays[4], int laneMask, const float maxDist[4], const Object* const ignore[4]) const {
    if (laneMask == 0) return 0;

    int blocked = 0;
    for (const auto& p : planes)
        for (int l = 0; l < 4; ++l)
            if ((laneMask & ~blocked & (1 << l)) && p.ptr != ignore[l] && blocks(p, rays[l], maxDist[l]))
                blocked |= 1 << l;
    if (nodes.empty() || (laneMask & ~blocked) == 0) return blocked;

    const RayPacket4 packet(rays);
    const __m128 dist = _mm_loadu_ps(maxDist);

    int stack[BVH_STACK_SIZE];
    int masks[BVH_STACK_SIZE];
    int sp = 0;

    __m128 tn;
    int rootMask = intersectBox4(nodes[0].box, packet, dist, tn) & laneMask & ~blocked;
    if (rootMask) { stack[sp] = 0; masks[sp] = rootMask; ++sp; }

    while (sp > 0) {
        --sp;
        const int active = masks[sp] & ~blocked;
        if (!active) continue;
        const BVHNode& node = nodes[stack[sp]];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                const ObjectCache& item = items[i];
                int m = active & ~blocked;
                // o objeto nao sombreia a si mesmo (cada raio tem o seu objeto de origem)
                for (int l = 0; l < 4; ++l)
                    if (item.ptr == ignore[l]) m &= ~(1 << l);
                if (m && node.count > 1) m &= intersectBox4(item.box, packet, dist, tn);
                if (!m) continue;

                if (item.isMesh && item.ptr->isIdentity) {
                    blocked |= static_cast<const Mesh*>(item.ptr)->occludedPacket(packet, m, dist);
                }
                else {
                    // objetos analiticos e malhas com transformacao: caminho escalar, raio a raio
                    for (int l = 0; l < 4; ++l)
                        if ((m & (1 << l)) && blocks(item, rays[l], maxDist[l])) blocked |= 1 << l;
                }
                if ((laneMask & ~blocked) == 0) return blocked;
            }
            continue;
        }

        const int mA = intersectBox4(nodes[node.left].box, packet, dist, tn) & active;
        const int mB = intersectBox4(nodes[node.left + 1].box, packet, dist, tn) & active;
        if (mA) { stack[sp] = node.left; masks[sp] = mA; ++sp; }
        if (mB) { stack[sp] = node.left + 1; masks[sp] = mB; ++sp; }
    }
    return blocked;
}

namespace {

// Raios em SoA para o kernel AVX: rd[k * 8 + lane]
void packRays8(const Ray rays[8], float* rd) {
    for (int l = 0; l < 8; ++l) {
        const Ray& r = rays[l];
        rd[0 * 8 + l] = r.origin.position.x; rd[1 * 8 + l] = r.origin.position.y; rd[2 * 8 + l] = r.origin.position.z;
        rd[3 * 8 + l] = r.direction.x;       rd[4 * 8 + l] = r.direction.y;       rd[5 * 8 + l] = r.direction.z;
        rd[6 * 8 + l] = r.invDir.x;          rd[7 * 8 + l] = r.invDir.y;          rd[8 * 8 + l] = r.invDir.z;
    }
}

} // namespace

void SceneBVH::intersectClosest8(const Ray rays[8], int laneMask, SceneHit hits[8]) const {
    if (laneMask == 0) return;

    for (const auto& p : planes)
        for (int l = 0; l < 8; ++l)
            if (laneMask & (1 << l)) testClosest(p, rays[l], hits[l]);
    if (nodes.empty()) return;

    KHits8 kh;
    for (int l = 0; l < 8; ++l) {
        // raios inativos: t = -1, nenhuma caixa/triangulo passa no teste
        kh.t[l] = (laneMask & (1 << l)) ? hits[l].t : -1.0f;
        kh.item[l] = hits[l].item ? KHIT_SCALAR : KHIT_NONE;
        kh.tri[l] = -1;
        kh.u[l] = 0.0f;
        kh.v[l] = 0.0f;
    }

    alignas(32) float rd[KRAY_FLOATS];
    packRays8(rays, rd);

    struct Ctx { const SceneBVH* self; const Ray* rays; SceneHit* hits; KHits8* kh; };
    Ctx ctx{ this, rays, hits, &kh };
    // Objetos analiticos e malhas com transformacao: mesmo teste escalar de intersectClosest4
    KClosestFn scalarFn = [](void* c, int itemIndex, int lane) {
        Ctx& x = *static_cast<Ctx*>(c);
        SceneHit tmp;
        tmp.t = x.kh->t[lane];
        testClosest(x.self->items[itemIndex], x.rays[lane], tmp);
        if (tmp.item) {
            x.hits[lane] = tmp;
            x.kh->t[lane] = tmp.t;
            x.kh->item[lane] = KHIT_SCALAR;
        }
    };

    avxIntersectClosest8(kScene, rd, laneMask, kh, scalarFn, &ctx);

    for (int l = 0; l < 8; ++l) {
        if (!(laneMask & (1 << l)) || kh.item[l] < 0) continue;
        // o vencedor foi um triangulo testado no kernel
        SceneHit& h = hits[l];
        h.t = kh.t[l];
        h.item = &items[kh.item[l]];
        h.meshHit = HitRecord();
        h.meshHit.t = kh.t[l];
        h.meshHit.hitTriangle = kTriPtrs[kh.tri[l]];
        h.meshHit.u = kh.u[l];
        h.meshHit.v = kh.v[l];
    }
}

int SceneBVH::occluded8(const Ray rays[8], int laneMask, const float maxDist[8], const Object* const ignore[8]) const {
    if (laneMask == 0) return 0;

    int blocked = 0;
    for (const auto& p : planes)
        for (int l = 0; l < 8; ++l)
            if ((laneMask & ~blocked & (1 << l)) && p.ptr != ignore[l] && blocks(p, rays[l], maxDist[l]))
                blocked |= 1 << l;
    if (nodes.empty() || (laneMask & ~blocked) == 0) return blocked;

    alignas(32) float rd[KRAY_FLOATS];
    packRays8(rays, rd);
    const void* ign[8];
    for (int l = 0; l < 8; ++l) ign[l] = ignore[l];

    struct Ctx { const SceneBVH* self; const Ray* rays; const float* maxDist; };
    Ctx ctx{ this, rays, maxDist };
    KBlocksFn scalarFn = [](void* c, int itemIndex, int lane) -> bool {
        Ctx& x = *static_cast<Ctx*>(c);
        return blocks(x.self->items[itemIndex], x.rays[lane], x.maxDist[lane]);
    };

    blocked |= avxOccluded8(kScene, rd, laneMask & ~blocked, maxDist, ign, scalarFn, &ctx);
    return blocked;
}

bool SceneBVH::occluded(const Ray& ray, float maxDist, const Object* ignore) const {
    for (const auto& p : planes) {
        if (p.ptr != ignore && blocks(p, ray, maxDist)) return true;
    }
    if (nodes.empty()) return false;

    int stack[BVH_STACK_SIZE];
    int sp = 0;

    float tNear, tFar;
    if (nodes[0].box.intersect(ray, tNear, tFar) && tNear <= maxDist) stack[sp++] = 0;

    while (sp > 0) {
        const BVHNode& node = nodes[stack[--sp]];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                if (items[i].ptr == ignore) continue;
                if (node.count > 1 && !(items[i].box.intersect(ray, tNear, tFar) && tNear <= maxDist)) continue;
                if (blocks(items[i], ray, maxDist)) return true;
            }
            continue;
        }

        for (int child = node.left; child <= node.left + 1; ++child) {
            if (nodes[child].box.intersect(ray, tNear, tFar) && tNear <= maxDist) {
                stack[sp++] = child;
            }
        }
    }
    return false;
}
