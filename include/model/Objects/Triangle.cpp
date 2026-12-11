#include "model/Objects/Triangle.h"
#include "operations/Operations.h"
#include <glm/gtc/constants.hpp>
#include <cmath>
#include <iostream>

using namespace Operations;

Triangle::Triangle(
	const Point& v0,
	const Point& v1,
	const Point& v2,
	const glm::vec2& uv0,
	const glm::vec2& uv1,
	const glm::vec2& uv2,
	const glm::vec3& Ka,
	const glm::vec3& Kd,
	const glm::vec3& Ks,
	float shin
)
	: v0(v0), v1(v1), v2(v2), uv0(uv0), uv1(uv1), uv2(uv2)
{
	K_ambient = Ka;
	K_diffuse = Kd;
	K_specular = Ks;
	shininess = shin;

	e1 = glm::vec3(v1.position) - glm::vec3(v0.position);
	e2 = glm::vec3(v2.position) - glm::vec3(v0.position);
	nLocal = glm::normalize(glm::cross(e1, e2));
}

bool Triangle::intersect(const Ray& ray, float& t_out) const {
	if (isIdentity) return intersectLocal(ray, t_out);
	Ray localRay = transformRay(ray, invModel);
	return intersectLocal(localRay, t_out);
}

bool Triangle::intersectLocal(const Ray& ray, float& t_out) const {
	const float EPSILON = 1e-6f;

	glm::vec3 pvec = glm::cross(glm::vec3(ray.direction), e2);
	float det = glm::dot(e1, pvec);

	if (fabs(det) < EPSILON)
		return false;

	float invDet = 1.0f / det;

	glm::vec3 tvec = glm::vec3(ray.origin.position) - glm::vec3(v0.position);
	float u = glm::dot(tvec, pvec) * invDet;
	if (u < 0.0f || u > 1.0f)
		return false;

	glm::vec3 qvec = glm::cross(tvec, e1);
	float v = glm::dot(glm::vec3(ray.direction), qvec) * invDet;
	if (v < 0.0f || u + v > 1.0f)
		return false;

	float t = glm::dot(e2, qvec) * invDet;

	if (t > EPSILON) {
		t_out = t;
		return true;
	}

	return false;
}

glm::vec3 Triangle::getNormal(const glm::vec3& Pi, const glm::vec3& rayDir) const
{
	// usa a normal e a normalMatrix ja calculadas (antes: inversa de matriz a cada chamada)
	glm::vec3 normalWorld = isIdentity ? nLocal : glm::normalize(normalMatrix * nLocal);

	if (glm::dot(normalWorld, rayDir) > 0.0f)
		normalWorld = -normalWorld;

	return normalWorld;
}

AABB Triangle::getAABB() const {
	AABB box;
	box.min = glm::min(glm::vec3(v0.position), glm::min(glm::vec3(v1.position), glm::vec3(v2.position)));
	box.max = glm::max(glm::vec3(v0.position), glm::max(glm::vec3(v1.position), glm::vec3(v2.position)));
	return box;
}

bool Triangle::intersectBaricentric(const Ray& ray, float& t_out, float& u_out, float& v_out) const {
	const float EPSILON = 1e-6f;

	glm::vec3 pvec = glm::cross(glm::vec3(ray.direction), e2);
	float det = glm::dot(e1, pvec);

	if (fabs(det) < EPSILON)
		return false;

	float invDet = 1.0f / det;

	glm::vec3 tvec = glm::vec3(ray.origin.position) - glm::vec3(v0.position);
	float u = glm::dot(tvec, pvec) * invDet;
	if (u < 0.0f || u > 1.0f)
		return false;

	glm::vec3 qvec = glm::cross(tvec, e1);
	float v = glm::dot(glm::vec3(ray.direction), qvec) * invDet;
	if (v < 0.0f || u + v > 1.0f)
		return false;

	float t = glm::dot(e2, qvec) * invDet;
	u_out = u; 
	v_out = v; 
	t_out = t;
	return true;
}