#pragma once
#include "model/Objects/Object.h"
#include "model/Objects/Triangle.h"
#include <vector>
#include <limits>
#include <memory>
#include <string>
#include "model/AABB.h"
#include "model/BVH.h"
#include "model/RayPacket.h"
#include <iostream>

struct HitRecord {
    float t = std::numeric_limits<float>::infinity();
    const Triangle* hitTriangle = nullptr;
    float u, v;
};

// Textura RGB8 em memoria (linha a linha, origem embaixo a esquerda como o stbi com flip).
struct Texture {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> data;
};

class Mesh : public Object {
public:
    std::vector<Triangle> triangles;
    AABB boundingBox;
    std::vector<BVHNode> bvh; // BVH sobre os triangulos (em espaco local); bvh[0] e a raiz

    // Compartilhada entre malhas que usam o mesmo arquivo (cache por caminho em loadTexture).
    std::shared_ptr<const Texture> texture;
    bool hasTexture = false;

    // Lado maximo (em pixels) das texturas carregadas; maiores sao reduzidas com media de area
    // ao carregar. 0 = sem limite. Precisa ser definido antes do primeiro loadTexture.
    static int maxTextureSize;

    Mesh(const std::vector<Triangle>& tris);

    // Compatibilidade com Object (Assinatura Original)
    // NOTA: Esta função sozinha não é ideal para threads se salvar estado no objeto.
    virtual bool intersect(const Ray& ray, float& t_out) const override;
    virtual glm::vec3 getNormal(const glm::vec3& Pi, const glm::vec3& rayDir) const override;

    // Versões Otimizadas para Threads (Passando HitRecord explicitamente)
    bool intersectWithHitRecord(const Ray& ray, HitRecord& hit) const;
    glm::vec3 getNormalFromHit(const HitRecord& hit, const glm::vec3& Pi) const;

    // Para raios de sombra: retorna true no PRIMEIRO triangulo com 0.001 < t < maxDist
    // (nao precisa achar o mais proximo, so saber se existe algum bloqueando).
    bool intersectAny(const Ray& ray, float maxDist) const;

    // Versao em pacote (4 raios, SSE) de intersectWithHitRecord. SO para malhas com isIdentity
    // (o pacote esta em espaco de mundo). laneMask: raios ativos. tBest[i]: melhor t atual do raio i
    // (entrada/saida). hits[i] e preenchido para os raios que acharam um triangulo mais proximo.
    // Retorna a mascara desses raios.
    int intersectPacket(const RayPacket4& packet, int laneMask, float tBest[4], HitRecord hits[4]) const;

    // Versao em pacote de intersectAny (raios de sombra). SO para malhas com isIdentity.
    // Retorna a mascara dos raios (dentre laneMask) bloqueados por algum triangulo com
    // 0.001 < t < maxDist do proprio raio.
    int occludedPacket(const RayPacket4& packet, int laneMask, __m128 maxDist) const;

    void loadTexture(const std::string& path);

    void loadFromObj(const std::string& path);

    glm::vec3 getDiffuseColor(const HitRecord& hit) const;

    void updateAABB();

    // (Re)constroi a BVH. REORDENA 'triangles': chame antes de guardar ponteiros para triangulos.
    // Chamada automaticamente no construtor e em loadFromObj.
    void rebuildBVH();

    virtual AABB getAABB() const override;

    AABB Mesh::getWorldAABB() const;
};