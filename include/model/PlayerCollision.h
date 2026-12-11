#pragma once
#include <glm/glm.hpp>
#include "model/SceneBVH.h"

// Colisao do "modo pessoa": o jogador e um cilindro vertical de raio PLAYER_RADIUS, com os pes no
// chao (y = 0) e os olhos a PLAYER_EYE_HEIGHT. A colisao usa raios na mesma BVH do render, entao
// vale para qualquer objeto da cena (malhas, malhas com transformacao, esferas, cilindros, cones).

constexpr float PLAYER_RADIUS = 0.25f;     // metros
constexpr float PLAYER_EYE_HEIGHT = 1.5f;  // altura dos olhos (a mesma da camera inicial)

// Move o jogador (posicao dos olhos) por 'delta' no plano XZ, sem atravessar objetos: se encostar
// em algo, e empurrado para fora (e assim desliza ao longo de paredes). Retorna a nova posicao.
glm::vec3 moveWithCollision(const SceneBVH& scene, const glm::vec3& eyePos, const glm::vec2& delta);

// Empurra o jogador para fora de objetos que estejam a menos de PLAYER_RADIUS (ex.: ao entrar no
// modo pessoa vindo da camera flutuante).
glm::vec3 resolvePenetration(const SceneBVH& scene, const glm::vec3& eyePos);
