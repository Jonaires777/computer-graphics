#include "model/Objects/Sphere.h"
#include "operations/Operations.h"
#include <glm/gtc/constants.hpp>
#include <cmath>
#include <iostream>

using namespace Operations;

Sphere::Sphere(
    const Point& c, 
    float r, 
    const glm::vec3& Ka,
    const glm::vec3& Kd,
    const glm::vec3& Ks,
    float shin
)
    : center(c), radius(r)
{
    K_ambient = Ka;
    K_diffuse = Kd;
    K_specular = Ks;
    shininess = shin;
}

bool Sphere::intersect(const Ray& ray, float& t_out) const {
    if (isIdentity) return intersectLocal(ray, t_out);
    Ray localRay = transformRay(ray, invModel);
    return intersectLocal(localRay, t_out);
}

bool Sphere::intersectLocal(const Ray& ray, float& t_out) const {
    glm::vec3 O = glm::vec3(ray.origin.position);
    glm::vec3 D = glm::vec3(ray.direction); // ja normalizada no construtor do Ray

    glm::vec3 C = glm::vec3(center.position);
    glm::vec3 oc = O - C;
    float a = glm::dot(D, D);
    float b = 2.0f * glm::dot(oc, D);
    float c = glm::dot(oc, oc) - radius * radius;

    float disc = b * b - 4 * a * c;
    if (disc < 0.0f) {
        return false;
    }

    float sqrtDisc = std::sqrt(disc);
    float t1 = (-b - sqrtDisc) / (2.0f * a);
    float t2 = (-b + sqrtDisc) / (2.0f * a);

    t_out = (t1 > 1e-4f) ? t1 : ((t2 > 1e-4f) ? t2 : -1.0f);
    return t_out > 0;
}

glm::vec3 Sphere::getNormal(const glm::vec3& Pi, const glm::vec3& rayDir) const
{
    // -------- 1. Converte Pi para espaço local --------
    glm::vec3 PiLocal = isIdentity ? Pi : glm::vec3(invModel * glm::vec4(Pi, 1.0f));
    glm::vec3 centerLocal = glm::vec3(center.position);

    // -------- 2. Normal local --------
    glm::vec3 normalLocal = glm::normalize(PiLocal - centerLocal);

    // -------- 3. Transforma normal para world --------
    glm::vec3 normalWorld = glm::normalize(normalMatrix * normalLocal);

    // -------- 4. Orientação correta --------
    if (glm::dot(normalWorld, rayDir) > 0.0f)
        normalWorld = -normalWorld;

    return normalWorld;
}

AABB Sphere::getAABB() const {
    AABB box;
    glm::vec3 c = glm::vec3(center.position);
    box.min = c - glm::vec3(radius);
    box.max = c + glm::vec3(radius);
    return box;
}