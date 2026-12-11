#include "model/PlayerCollision.h"
#include <cmath>

namespace {

// Alturas (acima dos pes) em que o corpo e testado: da canela ate a cabeca.
// Objetos mais baixos que a primeira altura (ex.: um tapete) nao bloqueiam.
constexpr float PROBE_HEIGHTS[] = { 0.15f, 0.6f, 1.1f, 1.45f };
constexpr int PROBE_DIRECTIONS = 24;    // direcoes horizontais testadas em volta do corpo
constexpr int MAX_PUSH_ITERATIONS = 4;  // cantos: uma parede por iteracao
constexpr float MAX_STEP = 0.1f;        // passo maximo por teste (< raio: nao atravessa paredes finas)
constexpr float SKIN = 0.001f;          // folga para nao ficar exatamente encostado

struct Probe { float dist; glm::vec2 dir; };

// Objeto mais proximo do eixo do corpo, entre todas as alturas e direcoes (dist >= PLAYER_RADIUS: nada perto)
Probe closestObstacle(const SceneBVH& scene, const glm::vec3& eyePos) {
    static const struct Dirs {
        glm::vec2 d[PROBE_DIRECTIONS];
        Dirs() {
            for (int k = 0; k < PROBE_DIRECTIONS; ++k) {
                const float a = 6.28318530718f * k / PROBE_DIRECTIONS;
                d[k] = glm::vec2(std::cos(a), std::sin(a));
            }
        }
    } dirs;

    Probe best{ PLAYER_RADIUS, glm::vec2(0.0f) };
    const float feetY = eyePos.y - PLAYER_EYE_HEIGHT;

    // Alturas testadas: as fixas e, alem delas, a de tampos finos (mesa, prateleira) sob o corpo.
    // Um tampo fino pode ficar entre duas alturas fixas; raios verticais para baixo, no centro e
    // em volta do corpo, acham o topo dele, e o teste horizontal e repetido logo abaixo desse topo.
    float heights[16];
    int nHeights = 0;
    for (float h : PROBE_HEIGHTS) heights[nHeights++] = h;
    const float topH = PROBE_HEIGHTS[sizeof(PROBE_HEIGHTS) / sizeof(PROBE_HEIGHTS[0]) - 1];
    for (int k = -1; k < 8 && nHeights < 16; ++k) {
        glm::vec2 xz(eyePos.x, eyePos.z);
        if (k >= 0) xz += dirs.d[k * PROBE_DIRECTIONS / 8] * (PLAYER_RADIUS * 0.95f);
        SceneHit hit;
        scene.intersectClosest(Ray(Point(xz.x, feetY + topH, xz.y, 1.0f), glm::vec4(0.0f, -1.0f, 0.0f, 0.0f)), hit);
        if (!hit.item) continue;
        const float surfaceH = topH - hit.t - 0.01f; // 1 cm abaixo do topo da superficie
        if (surfaceH <= PROBE_HEIGHTS[0]) continue;  // chao ou algo baixo demais para bloquear
        bool known = false;
        for (int i = 0; i < nHeights; ++i) known |= std::fabs(heights[i] - surfaceH) < 0.02f;
        if (!known) heights[nHeights++] = surfaceH;
    }

    for (int hi = 0; hi < nHeights; ++hi) {
        const Point origin(eyePos.x, feetY + heights[hi], eyePos.z, 1.0f);
        for (const glm::vec2& d : dirs.d) {
            SceneHit hit;
            scene.intersectClosest(Ray(origin, glm::vec4(d.x, 0.0f, d.y, 0.0f)), hit);
            // a direcao do raio e unitaria, entao t e a distancia ate o obstaculo
            if (hit.item && hit.t < best.dist) best = { hit.t, d };
        }
    }
    return best;
}

} // namespace

glm::vec3 resolvePenetration(const SceneBVH& scene, const glm::vec3& eyePos) {
    glm::vec3 p = eyePos;
    for (int it = 0; it < MAX_PUSH_ITERATIONS; ++it) {
        const Probe o = closestObstacle(scene, p);
        if (o.dist >= PLAYER_RADIUS) break;
        // a direcao com o obstaculo mais proximo aproxima a normal da superficie: recua por ela
        const float push = PLAYER_RADIUS - o.dist + SKIN;
        p.x -= o.dir.x * push;
        p.z -= o.dir.y * push;
    }
    return p;
}

glm::vec3 moveWithCollision(const SceneBVH& scene, const glm::vec3& eyePos, const glm::vec2& delta) {
    const float len = glm::length(delta);
    if (len <= 0.0f) return eyePos;

    const int steps = (int)std::ceil(len / MAX_STEP);
    const glm::vec2 step = delta / float(steps);
    glm::vec3 p = eyePos;
    for (int s = 0; s < steps; ++s) {
        p.x += step.x;
        p.z += step.y;
        p = resolvePenetration(scene, p);
    }
    return p;
}
