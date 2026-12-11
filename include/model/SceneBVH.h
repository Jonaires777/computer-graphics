#pragma once
#include <vector>
#include <cfloat>
#include "model/BVH.h"
#include "model/ObjectCache.h"
#include "model/Objects/Mesh.h"
#include "model/Ray.h"
#include "model/RayPacket.h"

// Resultado do raio mais proximo na cena
struct SceneHit {
    const ObjectCache* item = nullptr; // objeto atingido (nullptr = nada)
    float t = FLT_MAX;
    HitRecord meshHit;                 // valido quando item->isMesh
};

// BVH sobre os objetos da cena (nivel de cima). Cada Mesh tem a sua propria BVH de triangulos.
// Planos (AABB infinita) ficam fora da arvore e sao testados sempre.
// A cena e estatica: construa uma vez com build(); refaca se algum objeto se mover.
class SceneBVH {
public:
    void build(const std::vector<ObjectCache>& objects);

    // Acerto mais proximo (raios primarios / picking)
    bool intersectClosest(const Ray& ray, SceneHit& hit) const;

    // Mesmo que intersectClosest, para 4 raios de uma vez (pacote SSE).
    // laneMask: raios validos (bit i = rays[i]). Resultado de cada raio em hits[i].
    void intersectClosest4(const Ray rays[4], int laneMask, SceneHit hits[4]) const;

    // Raio de sombra: true se algum objeto (exceto 'ignore') bloqueia antes de maxDist
    bool occluded(const Ray& ray, float maxDist, const Object* ignore) const;

    // Mesmo que occluded, para 4 raios de sombra de uma vez (pacote SSE), cada um com seu
    // maxDist e seu objeto ignorado. Retorna a mascara dos raios (dentre laneMask) bloqueados.
    int occluded4(const Ray rays[4], int laneMask, const float maxDist[4], const Object* const ignore[4]) const;

private:
    std::vector<ObjectCache> items;  // na ordem das folhas da BVH
    std::vector<ObjectCache> planes;
    std::vector<BVHNode> nodes;
};
