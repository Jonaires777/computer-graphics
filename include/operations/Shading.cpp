#include "operations/Shading.h"
#include "operations/Operations.h"
#include "model/Objects/Plane.h" 
#include "model/Objects/Mesh.h"
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

float g_lightContributionCutoff = 0.5f / 255.0f; // menos de meio nivel de cor (de 255) por luz

namespace {

inline int occludedN(const SceneBVH& scene, const Ray (&rays)[4], int mask, const float (&dist)[4], const Object* const (&ignore)[4]) {
    return scene.occluded4(rays, mask, dist, ignore);
}
inline int occludedN(const SceneBVH& scene, const Ray (&rays)[8], int mask, const float (&dist)[8], const Object* const (&ignore)[8]) {
    return scene.occluded8(rays, mask, dist, ignore);
}

// Sombreamento de N pixels juntos (N = 4: pacote SSE; N = 8: kernel AVX)
template <int N>
void shadePacket(
    const ShadeInput* in,
    const std::vector<Light*>& lights,
    const glm::vec3& I_A,
    const SceneBVH& scene,
    glm::vec3* out
) {
    using namespace Operations;

    int validMask = 0;
    glm::vec3 v[N], Kd_atual[N], I_total[N];
    for (int k = 0; k < N; ++k) {
        if (!in[k].valid) continue;
        validMask |= 1 << k;
        v[k] = -in[k].D;
        Kd_atual[k] = in[k].mat.Kd;
        if (in[k].hitMesh && in[k].hitMesh->hasTexture) {
            Kd_atual[k] = in[k].hitMesh->getDiffuseColor(in[k].mainHit);
        }
        I_total[k] = in[k].mat.Ka * Kd_atual[k] * I_A;
    }

    for (const Light* light : lights) {
        if (light->intensity == glm::vec3(0.0f))
            continue;

        // 1) contribuicao de cada pixel (mesmas contas de shade())
        int needShadow = 0;
        glm::vec3 contribution[N];
        float dist[N] = {};
        glm::vec3 l[N];
        for (int k = 0; k < N; ++k) {
            if (!(validMask & (1 << k))) continue;
            const glm::vec3& n = in[k].n;
            float attenuation;
            if (!light->illuminate(in[k].Pi, l[k], dist[k], attenuation))
                continue;

            glm::vec3 r = glm::normalize(2.0f * glm::dot(n, l[k]) * n - l[k]);
            glm::vec3 I_diff = compMul(light->intensity, Kd_atual[k]) * glm::max(0.0f, glm::dot(l[k], n));
            glm::vec3 I_spec = compMul(light->intensity, in[k].mat.Ks) * std::pow(glm::max(0.0f, glm::dot(v[k], r)), in[k].mat.shininess);

            contribution[k] = attenuation * (I_diff + I_spec);
            float strongest = glm::max(contribution[k].r, glm::max(contribution[k].g, contribution[k].b));
            if (strongest <= g_lightContributionCutoff)
                continue;
            needShadow |= 1 << k;
        }
        if (!needShadow) continue;

        // 2) raios de sombra dos pixels que precisam, juntos num pacote
        int first = 0;
        while (!(needShadow & (1 << first))) ++first;
        auto makeShadowRay = [&](int k) {
            glm::vec3 shadow_origin = in[k].Pi + 1e-4f * in[k].n;
            return Ray(Point(shadow_origin.x, shadow_origin.y, shadow_origin.z, 1.0f), glm::vec4(l[k], 0.0f));
        };
        const Ray r0 = makeShadowRay(first);
        Ray shadowRays[N];
        const Object* ignore[N] = {};
        for (int k = 0; k < N; ++k) {
            shadowRays[k] = r0; // raios inativos: copia, desligados pela mascara
            if (!(needShadow & (1 << k))) continue;
            if (k != first) shadowRays[k] = makeShadowRay(k);
            ignore[k] = in[k].hitObject;
        }
        const int blocked = occludedN(scene, shadowRays, needShadow, dist, ignore);

        // 3) soma a luz nos pixels que nao estao na sombra
        for (int k = 0; k < N; ++k) {
            if ((needShadow & ~blocked) & (1 << k)) I_total[k] += contribution[k];
        }
    }

    for (int k = 0; k < N; ++k) {
        if (validMask & (1 << k)) out[k] = glm::clamp(I_total[k], glm::vec3(0), glm::vec3(1));
    }
}

} // namespace

void shade4(const ShadeInput in[4], const std::vector<Light*>& lights, const glm::vec3& I_A,
            const SceneBVH& scene, glm::vec3 out[4]) {
    shadePacket<4>(in, lights, I_A, scene, out);
}

void shade8(const ShadeInput in[8], const std::vector<Light*>& lights, const glm::vec3& I_A,
            const SceneBVH& scene, glm::vec3 out[8]) {
    shadePacket<8>(in, lights, I_A, scene, out);
}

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
