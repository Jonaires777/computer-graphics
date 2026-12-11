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
