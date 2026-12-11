#pragma once
#include "model/Ray.h"
#include "model/Light.h"
#include "model/Objects/Object.h"
#include "model/ObjectCache.h"
#include "model/Objects/Mesh.h"
#include "model/SceneBVH.h"
#include <glm/glm.hpp>
#include <vector>
#include <memory>

// Material do ponto atingido. Passado por parametro para nao escrever no objeto compartilhado
// entre threads (antes o Mesh tinha seus K_* sobrescritos pelo triangulo atingido em cada pixel).
struct Material {
    glm::vec3 Ka;
    glm::vec3 Kd;
    glm::vec3 Ks;
    float shininess;
};

// Contribuicao minima de uma luz (no canal mais forte, escala 0..1) para valer a pena tracar o
// raio de sombra. Abaixo disso a luz e descartada naquele ponto: o erro por luz fica abaixo
// desse valor. 0 = so descarta contribuicao exatamente zero (sem perda nenhuma).
extern float g_lightContributionCutoff;

// Tudo que o sombreamento precisa saber de um pixel (versao em pacote, shade4).
struct ShadeInput {
    bool valid = false;               // false: pixel sem acerto (ou fora do tile)
    glm::vec3 Pi;                     // ponto atingido (mundo)
    glm::vec3 n;                      // normal (mundo)
    glm::vec3 D;                      // direcao do raio primario (normalizada)
    const Object* hitObject = nullptr;
    const Mesh* hitMesh = nullptr;    // != nullptr quando hitObject e uma Mesh
    Material mat;
    HitRecord mainHit;
};

// Mesmo resultado que chamar shade() em cada um dos 4 pixels, mas os raios de sombra dos
// pixels que precisam de teste para a mesma luz sao tracados juntos (pacote SSE).
// out[i] so e escrito para in[i].valid.
void shade4(
    const ShadeInput in[4],
    const std::vector<Light*>& lights,
    const glm::vec3& I_A,
    const SceneBVH& scene,
    glm::vec3 out[4]
);

// Mesmo que shade4, para 8 pixels (raios de sombra no kernel AVX). SO chame se cpuSupportsAVX().
void shade8(
    const ShadeInput in[8],
    const std::vector<Light*>& lights,
    const glm::vec3& I_A,
    const SceneBVH& scene,
    glm::vec3 out[8]
);

glm::vec3 shade(
    const glm::vec3& Pi,
    const glm::vec3& n,
    const Ray& ray,
    const std::vector<Light*>& lights,
    const glm::vec3& I_A,
    const Object& hitObject,
    const Mesh* hitMesh,                        // != nullptr quando hitObject e uma Mesh
    const Material& mat,
    const SceneBVH& scene,                      // usado nos raios de sombra
    const HitRecord& mainHit
);
