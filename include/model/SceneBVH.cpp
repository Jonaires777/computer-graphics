#include "model/SceneBVH.h"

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
