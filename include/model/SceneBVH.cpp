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
