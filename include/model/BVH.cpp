#include "model/BVH.h"
#include <algorithm>
#include <glm/glm.hpp>

namespace {

constexpr int BVH_SAH_MAX_DEPTH = 40;

float surfaceArea(const AABB& b) {
    glm::vec3 d = glm::max(b.max - b.min, glm::vec3(0.0f));
    return 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
}

AABB merge(const AABB& a, const AABB& b) {
    AABB r;
    r.min = glm::min(a.min, b.min);
    r.max = glm::max(a.max, b.max);
    return r;
}

struct Builder {
    const std::vector<AABB>& boxes;
    std::vector<glm::vec3> centroids;
    std::vector<BVHNode>& nodes;
    std::vector<int>& order;
    int maxLeafSize;
    std::vector<float> rightArea; // area acumulada da direita para a esquerda (reaproveitado)

    void sortByAxis(int begin, int end, int axis) {
        std::sort(order.begin() + begin, order.begin() + end, [&](int a, int b) {
            return centroids[a][axis] < centroids[b][axis];
        });
    }

    void build(int nodeIndex, int begin, int end, int depth) {
        const int n = end - begin;

        AABB bounds;
        for (int i = begin; i < end; ++i) bounds = merge(bounds, boxes[order[i]]);
        nodes[nodeIndex].box = bounds;

        if (n <= 1) {
            nodes[nodeIndex].left = begin;
            nodes[nodeIndex].count = n;
            return;
        }

        int bestAxis = -1;
        int bestSplit = -1; // quantidade de primitivos no filho esquerdo
        const float parentArea = surfaceArea(bounds);

        if (depth < BVH_SAH_MAX_DEPTH && parentArea > 0.0f) {
            // SAH: custo = 1 (travessia) + (A_esq * n_esq + A_dir * n_dir) / A_pai
            float bestCost = static_cast<float>(n); // custo de virar folha
            for (int axis = 0; axis < 3; ++axis) {
                sortByAxis(begin, end, axis);

                rightArea.assign(n, 0.0f);
                AABB acc;
                for (int i = n - 1; i > 0; --i) {
                    acc = merge(acc, boxes[order[begin + i]]);
                    rightArea[i] = surfaceArea(acc);
                }

                acc = AABB();
                for (int i = 1; i < n; ++i) {
                    acc = merge(acc, boxes[order[begin + i - 1]]);
                    float cost = 1.0f + (surfaceArea(acc) * i + rightArea[i] * (n - i)) / parentArea;
                    if (cost < bestCost) {
                        bestCost = cost;
                        bestAxis = axis;
                        bestSplit = i;
                    }
                }
            }

            if (bestAxis < 0 && n <= maxLeafSize) {
                // dividir nao compensa e a folha e pequena: vira folha
                nodes[nodeIndex].left = begin;
                nodes[nodeIndex].count = n;
                return;
            }
        }

        if (bestAxis < 0) {
            // Mediana no maior eixo: usada quando o SAH nao achou divisao util para uma folha grande,
            // quando a caixa e degenerada ou quando passou da profundidade maxima do SAH.
            glm::vec3 ext = bounds.max - bounds.min;
            bestAxis = (ext.x >= ext.y && ext.x >= ext.z) ? 0 : (ext.y >= ext.z ? 1 : 2);
            bestSplit = n / 2;
        }

        sortByAxis(begin, end, bestAxis);
        const int mid = begin + bestSplit;

        const int leftChild = static_cast<int>(nodes.size());
        nodes.emplace_back();
        nodes.emplace_back();
        nodes[nodeIndex].left = leftChild;
        nodes[nodeIndex].count = 0;

        build(leftChild, begin, mid, depth + 1);
        build(leftChild + 1, mid, end, depth + 1);
    }
};

} // namespace

void buildBVH(const std::vector<AABB>& primBoxes,
              std::vector<BVHNode>& nodes,
              std::vector<int>& order,
              int maxLeafSize) {
    nodes.clear();
    order.clear();
    if (primBoxes.empty()) return;

    const int n = static_cast<int>(primBoxes.size());
    order.resize(n);
    for (int i = 0; i < n; ++i) order[i] = i;

    Builder b{ primBoxes, {}, nodes, order, maxLeafSize, {} };
    b.centroids.resize(n);
    for (int i = 0; i < n; ++i) b.centroids[i] = 0.5f * (primBoxes[i].min + primBoxes[i].max);

    nodes.reserve(2 * n);
    nodes.emplace_back();
    b.build(0, 0, n, 0);
}
