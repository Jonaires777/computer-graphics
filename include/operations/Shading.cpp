#include "operations/Shading.h"
#include "operations/Operations.h"
#include "model/Objects/Plane.h" 
#include "model/Objects/Mesh.h"
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

float g_lightContributionCutoff = 0.5f / 255.0f; // menos de meio nivel de cor (de 255) por luz

glm::vec3 shade(
    const glm::vec3& Pi,
    const glm::vec3& n,
    const Ray& ray,
    const std::vector<Light*>& lights,
    const glm::vec3& I_A,
    const Object& hitObject,
    const Mesh* hitMesh,
    const Material& mat,
    const SceneBVH& scene,
    const HitRecord& mainHit
) {
    using namespace Operations;

    // ray.direction ja e normalizada no construtor do Ray
    glm::vec3 D = glm::vec3(ray.direction);
    glm::vec3 v = -D;

    glm::vec3 Kd_atual = mat.Kd;
    if (hitMesh && hitMesh->hasTexture) {
        Kd_atual = hitMesh->getDiffuseColor(mainHit);
    }

    glm::vec3 I_total = mat.Ka * Kd_atual * I_A;

    for (const Light* light : lights) {
        // Luz apagada nao contribui: nao gasta raio de sombra com ela
        if (light->intensity == glm::vec3(0.0f))
            continue;

        glm::vec3 l;
        float dist, attenuation;

        if (!light->illuminate(Pi, l, dist, attenuation))
            continue;

        // Calcula a contribuicao ANTES do raio de sombra: se ela e zero ou desprezivel
        // (ex.: face de costas para a luz, ou luz fraca e distante), o raio de sombra nao compensa.
        glm::vec3 r = glm::normalize(2.0f * glm::dot(n, l) * n - l);

        glm::vec3 I_diff = compMul(light->intensity, Kd_atual) * glm::max(0.0f, glm::dot(l, n));
        glm::vec3 I_spec = compMul(light->intensity, mat.Ks) * std::pow(glm::max(0.0f, glm::dot(v, r)), mat.shininess);

        glm::vec3 contribution = attenuation * (I_diff + I_spec);
        // (contribuicoes nunca sao negativas; com cutoff 0 isso equivale a "== 0")
        float strongest = glm::max(contribution.r, glm::max(contribution.g, contribution.b));
        if (strongest <= g_lightContributionCutoff)
            continue;

        glm::vec3 shadow_origin = Pi + 1e-4f * n;
        Ray shadow_ray = {
            Point(shadow_origin.x, shadow_origin.y, shadow_origin.z, 1.0f),
            glm::vec4(l, 0.0f)
        };

        // Sombra: qualquer objeto (exceto o proprio) entre o ponto e a luz
        if (scene.occluded(shadow_ray, dist, &hitObject))
            continue;

        I_total += contribution;
    }

    return glm::clamp(I_total, glm::vec3(0), glm::vec3(1));
}
