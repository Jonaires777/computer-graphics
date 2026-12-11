#pragma once
// Pacote de 4 raios em formato SoA (structure of arrays) para testar 4 raios de uma vez com SSE.
// SSE/SSE2 fazem parte de todo processador x64, entao isso roda em qualquer maquina x64.
#include <xmmintrin.h>
#include <emmintrin.h>
#include "model/Ray.h"
#include "model/AABB.h"

struct RayPacket4 {
    __m128 ox, oy, oz;   // origens
    __m128 dx, dy, dz;   // direcoes (normalizadas)
    __m128 ix, iy, iz;   // 1 / direcao

    // Monta o pacote a partir de 4 raios ja gerados (valores identicos aos dos raios escalares).
    explicit RayPacket4(const Ray r[4]) {
        ox = _mm_setr_ps(r[0].origin.position.x, r[1].origin.position.x, r[2].origin.position.x, r[3].origin.position.x);
        oy = _mm_setr_ps(r[0].origin.position.y, r[1].origin.position.y, r[2].origin.position.y, r[3].origin.position.y);
        oz = _mm_setr_ps(r[0].origin.position.z, r[1].origin.position.z, r[2].origin.position.z, r[3].origin.position.z);
        dx = _mm_setr_ps(r[0].direction.x, r[1].direction.x, r[2].direction.x, r[3].direction.x);
        dy = _mm_setr_ps(r[0].direction.y, r[1].direction.y, r[2].direction.y, r[3].direction.y);
        dz = _mm_setr_ps(r[0].direction.z, r[1].direction.z, r[2].direction.z, r[3].direction.z);
        ix = _mm_setr_ps(r[0].invDir.x, r[1].invDir.x, r[2].invDir.x, r[3].invDir.x);
        iy = _mm_setr_ps(r[0].invDir.y, r[1].invDir.y, r[2].invDir.y, r[3].invDir.y);
        iz = _mm_setr_ps(r[0].invDir.z, r[1].invDir.z, r[2].invDir.z, r[3].invDir.z);
    }
};

// Testa a caixa contra os 4 raios. Retorna a mascara (bit i = raio i) dos raios que entram na
// caixa antes do seu melhor acerto atual (tBest). tNearOut recebe o t de entrada de cada raio.
// Mesma formula de AABB::intersect.
inline int intersectBox4(const AABB& b, const RayPacket4& p, __m128 tBest, __m128& tNearOut) {
    __m128 t0x = _mm_mul_ps(_mm_sub_ps(_mm_set1_ps(b.min.x), p.ox), p.ix);
    __m128 t1x = _mm_mul_ps(_mm_sub_ps(_mm_set1_ps(b.max.x), p.ox), p.ix);
    __m128 t0y = _mm_mul_ps(_mm_sub_ps(_mm_set1_ps(b.min.y), p.oy), p.iy);
    __m128 t1y = _mm_mul_ps(_mm_sub_ps(_mm_set1_ps(b.max.y), p.oy), p.iy);
    __m128 t0z = _mm_mul_ps(_mm_sub_ps(_mm_set1_ps(b.min.z), p.oz), p.iz);
    __m128 t1z = _mm_mul_ps(_mm_sub_ps(_mm_set1_ps(b.max.z), p.oz), p.iz);

    __m128 tNear = _mm_max_ps(_mm_max_ps(_mm_min_ps(t0x, t1x), _mm_min_ps(t0y, t1y)), _mm_min_ps(t0z, t1z));
    __m128 tFar  = _mm_min_ps(_mm_min_ps(_mm_max_ps(t0x, t1x), _mm_max_ps(t0y, t1y)), _mm_max_ps(t0z, t1z));

    __m128 ok = _mm_and_ps(_mm_cmple_ps(tNear, tFar), _mm_cmpgt_ps(tFar, _mm_setzero_ps()));
    ok = _mm_and_ps(ok, _mm_cmple_ps(tNear, tBest));
    tNearOut = tNear;
    return _mm_movemask_ps(ok);
}

// Moller-Trumbore para 4 raios contra 1 triangulo (v0, e1 = v1 - v0, e2 = v2 - v0).
// Replica EXATAMENTE a ordem de operacoes de Triangle::intersectBaricentric (dot e cross do GLM),
// para cada raio dar o mesmo resultado bit a bit que o teste escalar.
// Retorna a mascara dos raios que acertam com 0.001 < t < tBest; t, u, v por raio em tOut/uOut/vOut.
inline int intersectTriangle4(const glm::vec3& v0, const glm::vec3& e1, const glm::vec3& e2,
                              const RayPacket4& p, __m128 tBest,
                              __m128& tOut, __m128& uOut, __m128& vOut) {
    const __m128 e1x = _mm_set1_ps(e1.x), e1y = _mm_set1_ps(e1.y), e1z = _mm_set1_ps(e1.z);
    const __m128 e2x = _mm_set1_ps(e2.x), e2y = _mm_set1_ps(e2.y), e2z = _mm_set1_ps(e2.z);

    // pvec = cross(dir, e2)
    __m128 px = _mm_sub_ps(_mm_mul_ps(p.dy, e2z), _mm_mul_ps(e2y, p.dz));
    __m128 py = _mm_sub_ps(_mm_mul_ps(p.dz, e2x), _mm_mul_ps(e2z, p.dx));
    __m128 pz = _mm_sub_ps(_mm_mul_ps(p.dx, e2y), _mm_mul_ps(e2x, p.dy));

    // det = dot(e1, pvec) = (x + y) + z
    __m128 det = _mm_add_ps(_mm_add_ps(_mm_mul_ps(e1x, px), _mm_mul_ps(e1y, py)), _mm_mul_ps(e1z, pz));

    // fabs(det) >= EPSILON
    const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
    __m128 ok = _mm_cmpge_ps(_mm_and_ps(det, absMask), _mm_set1_ps(1e-6f));
    if (_mm_movemask_ps(ok) == 0) return 0;

    __m128 invDet = _mm_div_ps(_mm_set1_ps(1.0f), det);

    // tvec = origem - v0
    __m128 tx = _mm_sub_ps(p.ox, _mm_set1_ps(v0.x));
    __m128 ty = _mm_sub_ps(p.oy, _mm_set1_ps(v0.y));
    __m128 tz = _mm_sub_ps(p.oz, _mm_set1_ps(v0.z));

    // u = dot(tvec, pvec) * invDet ; 0 <= u <= 1
    __m128 u = _mm_mul_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(tx, px), _mm_mul_ps(ty, py)), _mm_mul_ps(tz, pz)), invDet);
    ok = _mm_and_ps(ok, _mm_and_ps(_mm_cmpge_ps(u, _mm_setzero_ps()), _mm_cmple_ps(u, _mm_set1_ps(1.0f))));
    if (_mm_movemask_ps(ok) == 0) return 0;

    // qvec = cross(tvec, e1)
    __m128 qx = _mm_sub_ps(_mm_mul_ps(ty, e1z), _mm_mul_ps(e1y, tz));
    __m128 qy = _mm_sub_ps(_mm_mul_ps(tz, e1x), _mm_mul_ps(e1z, tx));
    __m128 qz = _mm_sub_ps(_mm_mul_ps(tx, e1y), _mm_mul_ps(e1x, ty));

    // v = dot(dir, qvec) * invDet ; v >= 0 e u + v <= 1
    __m128 v = _mm_mul_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(p.dx, qx), _mm_mul_ps(p.dy, qy)), _mm_mul_ps(p.dz, qz)), invDet);
    ok = _mm_and_ps(ok, _mm_and_ps(_mm_cmpge_ps(v, _mm_setzero_ps()), _mm_cmple_ps(_mm_add_ps(u, v), _mm_set1_ps(1.0f))));

    // t = dot(e2, qvec) * invDet ; 0.001 < t < tBest (mesmo criterio do Mesh)
    __m128 t = _mm_mul_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(e2x, qx), _mm_mul_ps(e2y, qy)), _mm_mul_ps(e2z, qz)), invDet);
    ok = _mm_and_ps(ok, _mm_and_ps(_mm_cmplt_ps(t, tBest), _mm_cmpgt_ps(t, _mm_set1_ps(0.001f))));

    tOut = t;
    uOut = u;
    vOut = v;
    return _mm_movemask_ps(ok);
}
