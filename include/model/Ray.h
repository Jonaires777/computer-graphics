#pragma once
#include <glm/glm.hpp>
#include "model/Point.h"

struct Ray
{
	Point origin;
	glm::vec4 direction;
	glm::vec3 invDir; // 1/direction, pre-calculado uma vez por raio (usado no teste de AABB)

	Ray(const Point& origin, const glm::vec4 direction) {
		this->origin = origin;
		this->direction = glm::normalize(direction);
		this->invDir = 1.0f / glm::vec3(this->direction);
	}

	Ray(const Point& origin, const Point& endPoint) {
		this->origin = origin;
		this->direction = glm::normalize(endPoint.position - origin.position);
		this->invDir = 1.0f / glm::vec3(this->direction);
	}
};