#pragma once
#include <vector>
#include "model/AABB.h"

// No de uma BVH (Bounding Volume Hierarchy) guardada em um vetor plano.
//  - No interno (count == 0): filhos em nodes[left] e nodes[left + 1].
//  - Folha      (count  > 0): primitivos [left, left + count) na ordem final.
struct BVHNode {
    AABB box;
    int left = 0;
    int count = 0;
};

// Profundidade maxima de pilha usada nas travessias. O construtor garante que a arvore
// nunca passa disso (acima de BVH_SAH_MAX_DEPTH ele troca SAH por divisao na mediana).
constexpr int BVH_STACK_SIZE = 64;

// Constroi a BVH sobre primitivos descritos pelas suas AABBs.
//  primBoxes : AABB de cada primitivo
//  nodes     : saida, nodes[0] e a raiz (vazio se nao houver primitivos)
//  order     : saida, order[i] = indice original do primitivo que fica na posicao i
//              (o chamador deve reordenar seus primitivos com isso)
//  maxLeafSize: folhas com ate esse numero de primitivos sao permitidas se o SAH achar vantajoso
void buildBVH(const std::vector<AABB>& primBoxes,
              std::vector<BVHNode>& nodes,
              std::vector<int>& order,
              int maxLeafSize = 4);
