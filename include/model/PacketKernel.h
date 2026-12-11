#pragma once
// Interface do kernel AVX (8 raios por vez). Este cabecalho e o kernel (PacketAVX.cpp) NAO incluem
// nada alem de tipos simples e <immintrin.h>: o arquivo do kernel e compilado com /arch:AVX, e se
// ele instanciasse funcoes inline/templates compartilhadas (GLM, std::vector, std::min...), o linker
// poderia usar essas versoes AVX no programa inteiro e quebrar a execucao em CPUs sem AVX.
// O kernel so e chamado depois de cpuSupportsAVX() confirmar o suporte.

// No de BVH em formato plano (copia de BVHNode)
struct KNode {
    float bmin[3];
    float bmax[3];
    int left;   // interno: filho esquerdo (direito = left + 1); folha: primeiro primitivo
    int count;  // 0 = no interno
};

// Triangulo em formato plano (v0 e as arestas e1 = v1 - v0, e2 = v2 - v0)
struct KTri {
    float v0[3];
    float e1[3];
    float e2[3];
};

enum : int {
    KITEM_PACKET_MESH = 0, // malha sem transformacao: triangulos testados no kernel
    KITEM_SCALAR = 1       // objeto analitico ou malha com transformacao: callback escalar
};

// Objeto (folha da BVH da cena)
struct KItem {
    float bmin[3];
    float bmax[3];
    const void* ptr;  // Object* original (so comparado, nunca acessado pelo kernel)
    int kind;
    int meshNode0;    // KITEM_PACKET_MESH: indice da raiz da BVH da malha em KScene::meshNodes
    int triBase;      // KITEM_PACKET_MESH: indice do primeiro triangulo da malha em KScene::tris
};

struct KScene {
    const KNode* nodes = nullptr;     // BVH da cena (nodes[0] = raiz)
    int nodeCount = 0;
    const KItem* items = nullptr;     // na ordem das folhas
    const KNode* meshNodes = nullptr; // BVHs de todas as malhas, concatenadas (indices relativos a meshNode0)
    const KTri* tris = nullptr;       // triangulos de todas as malhas, concatenados (relativos a triBase)
};

enum : int {
    KHIT_NONE = -1,   // nada atingido
    KHIT_SCALAR = -2  // atingido via callback escalar / plano: o chamador guarda o resultado
};

// Melhor acerto de cada um dos 8 raios
struct KHits8 {
    float t[8];
    int item[8];  // indice em KScene::items, KHIT_NONE ou KHIT_SCALAR
    int tri[8];   // indice global do triangulo (quando item >= 0)
    float u[8];
    float v[8];
};

// Raios em SoA: rays[k * 8 + lane], k = ox, oy, oz, dx, dy, dz, ix, iy, iz (72 floats)
constexpr int KRAY_FLOATS = 72;

// Callback escalar do acerto mais proximo: testa o item no raio 'lane' e, se achar algo mais
// proximo que hits.t[lane], atualiza hits.t[lane] e marca hits.item[lane] = KHIT_SCALAR.
using KClosestFn = void (*)(void* ctx, int itemIndex, int lane);
// Callback escalar de sombra: true se o item bloqueia o raio 'lane'.
using KBlocksFn = bool (*)(void* ctx, int itemIndex, int lane);

void avxIntersectClosest8(const KScene& scene, const float* rays, int laneMask,
                          KHits8& hits, KClosestFn scalarFn, void* ctx);

// Retorna a mascara dos raios bloqueados. ignore[lane]: Object* que o raio nao testa.
int avxOccluded8(const KScene& scene, const float* rays, int laneMask,
                 const float* maxDist, const void* const* ignore,
                 KBlocksFn scalarFn, void* ctx);
