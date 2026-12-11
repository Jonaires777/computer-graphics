#include "model/Objects/Mesh.h"
#include "operations/Operations.h"
#define STB_IMAGE_IMPLEMENTATION
#define TINYOBJLOADER_IMPLEMENTATION

#include <stb_image/stb_image.h>
#include <tiny_obj_loader/tiny_obj_loader.h>

#include <algorithm>
#include <limits>
#include <unordered_map>
#include <cstdint>
#include <cmath>

int Mesh::maxTextureSize = 1024;

namespace {

// Reduz 'src' (w x h, RGB8) para caber em maxSize mantendo a proporcao.
// Cada pixel de destino e a media dos pixels de origem que ele cobre (filtro de caixa).
Texture downscale(const unsigned char* src, int w, int h, int maxSize) {
    const float scale = static_cast<float>(maxSize) / static_cast<float>(std::max(w, h));
    Texture out;
    out.width = std::max(1, static_cast<int>(std::lround(w * scale)));
    out.height = std::max(1, static_cast<int>(std::lround(h * scale)));
    out.data.resize(size_t(out.width) * out.height * 3);

    for (int y = 0; y < out.height; ++y) {
        const int y0 = static_cast<int>(int64_t(y) * h / out.height);
        const int y1 = std::max(y0 + 1, static_cast<int>(int64_t(y + 1) * h / out.height));
        for (int x = 0; x < out.width; ++x) {
            const int x0 = static_cast<int>(int64_t(x) * w / out.width);
            const int x1 = std::max(x0 + 1, static_cast<int>(int64_t(x + 1) * w / out.width));
            uint64_t sum[3] = { 0, 0, 0 };
            for (int sy = y0; sy < y1; ++sy) {
                const unsigned char* row = src + (size_t(sy) * w + x0) * 3;
                for (int sx = x0; sx < x1; ++sx, row += 3) {
                    sum[0] += row[0]; sum[1] += row[1]; sum[2] += row[2];
                }
            }
            const uint64_t n = uint64_t(y1 - y0) * (x1 - x0);
            unsigned char* dst = &out.data[(size_t(y) * out.width + x) * 3];
            for (int k = 0; k < 3; ++k) dst[k] = static_cast<unsigned char>((sum[k] + n / 2) / n);
        }
    }
    return out;
}

// Carrega cada arquivo uma vez so; chamadas seguintes com o mesmo caminho reaproveitam.
// (Chamado apenas pela thread principal, fora do render.)
std::shared_ptr<const Texture> loadTextureCached(const std::string& path) {
    static std::unordered_map<std::string, std::shared_ptr<const Texture>> cache;
    auto it = cache.find(path);
    if (it != cache.end()) return it->second;

    stbi_set_flip_vertically_on_load(true);
    int w = 0, h = 0, channels = 0;
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &channels, 3);
    if (!pixels) return nullptr;

    auto tex = std::make_shared<Texture>();
    if (Mesh::maxTextureSize > 0 && std::max(w, h) > Mesh::maxTextureSize) {
        *tex = downscale(pixels, w, h, Mesh::maxTextureSize);
    }
    else {
        tex->width = w;
        tex->height = h;
        tex->data.assign(pixels, pixels + size_t(w) * h * 3);
    }
    stbi_image_free(pixels);

    cache[path] = tex;
    return tex;
}

} // namespace

Mesh::Mesh(const std::vector<Triangle>& tris) : triangles(tris) {
    for (const auto& tri : triangles) {
        boundingBox.min = glm::min(boundingBox.min, glm::vec3(tri.v0.position));
        boundingBox.min = glm::min(boundingBox.min, glm::vec3(tri.v1.position));
        boundingBox.min = glm::min(boundingBox.min, glm::vec3(tri.v2.position));

        boundingBox.max = glm::max(boundingBox.max, glm::vec3(tri.v0.position));
        boundingBox.max = glm::max(boundingBox.max, glm::vec3(tri.v1.position));
        boundingBox.max = glm::max(boundingBox.max, glm::vec3(tri.v2.position));
    }
    rebuildBVH();
}

void Mesh::rebuildBVH() {
    std::vector<AABB> boxes;
    boxes.reserve(triangles.size());
    for (const auto& tri : triangles) {
        AABB b = tri.getAABB();
        // pequena folga: evita caixas de espessura zero (triangulos alinhados aos eixos)
        b.min -= glm::vec3(1e-5f);
        b.max += glm::vec3(1e-5f);
        boxes.push_back(b);
    }

    std::vector<int> order;
    ::buildBVH(boxes, bvh, order);

    std::vector<Triangle> sorted;
    sorted.reserve(triangles.size());
    for (int idx : order) sorted.push_back(triangles[idx]);
    triangles.swap(sorted);
}

// Implementação da classe base (apenas para compatibilidade de interface)
bool Mesh::intersect(const Ray& ray, float& t_out) const {
    HitRecord tempHit;
    if (this->intersectWithHitRecord(ray, tempHit)) {
        t_out = tempHit.t;
        return true;
    }
    return false;
}

// Implementação da classe base (apenas para compatibilidade de interface)
glm::vec3 Mesh::getNormal(const glm::vec3& Pi, const glm::vec3& rayDir) const {
    return glm::vec3(0.0f);
}

bool Mesh::intersectWithHitRecord(const Ray& ray, HitRecord& hit) const {
    // Com model identidade o raio ja esta em espaco local, e a AABB local == AABB de mundo,
    // que quem chama ja testou. Entao so transformamos/testamos quando ha transformacao.
    const bool transformed = !isIdentity;
    const Ray localRay = transformed ? Operations::transformRay(ray, this->invModel) : ray;

    if (bvh.empty()) return false;

    float tNear, tFar;
    if (transformed && !bvh[0].box.intersect(localRay, tNear, tFar)) {
        return false;
    }

    // Travessia da BVH: visita primeiro o filho mais proximo e descarta caixas que comecam
    // depois do acerto mais proximo ja encontrado (hit.t). hit.t pode vir pre-preenchido pelo
    // chamador com o melhor t da cena, o que descarta ainda mais.
    struct Entry { int node; float tNear; };
    Entry stack[BVH_STACK_SIZE];
    int sp = 0;
    stack[sp++] = { 0, -FLT_MAX };

    bool hasHit = false;
    while (sp > 0) {
        const Entry e = stack[--sp];
        if (e.tNear > hit.t) continue;
        const BVHNode& node = bvh[e.node];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                const Triangle& tri = triangles[i];
                float t_tri, u_tri, v_tri;
                if (tri.intersectBaricentric(localRay, t_tri, u_tri, v_tri) && t_tri < hit.t && t_tri > 0.001f) {
                    hit.t = t_tri;
                    hit.hitTriangle = &tri;
                    hit.u = u_tri;
                    hit.v = v_tri;
                    hasHit = true;
                }
            }
            continue;
        }

        float tA, tB, f;
        const bool hitA = bvh[node.left].box.intersect(localRay, tA, f) && tA <= hit.t;
        const bool hitB = bvh[node.left + 1].box.intersect(localRay, tB, f) && tB <= hit.t;
        if (hitA && hitB) {
            // empilha o mais distante primeiro, para o mais proximo sair antes
            if (tA <= tB) { stack[sp++] = { node.left + 1, tB }; stack[sp++] = { node.left, tA }; }
            else          { stack[sp++] = { node.left, tA };     stack[sp++] = { node.left + 1, tB }; }
        }
        else if (hitA) stack[sp++] = { node.left, tA };
        else if (hitB) stack[sp++] = { node.left + 1, tB };
    }
    return hasHit;
}

bool Mesh::intersectAny(const Ray& ray, float maxDist) const {
    const bool transformed = !isIdentity;
    const Ray localRay = transformed ? Operations::transformRay(ray, this->invModel) : ray;

    if (bvh.empty()) return false;

    float tNear, tFar;
    if (transformed && !bvh[0].box.intersect(localRay, tNear, tFar)) {
        return false;
    }

    int stack[BVH_STACK_SIZE];
    int sp = 0;
    stack[sp++] = 0;

    while (sp > 0) {
        const BVHNode& node = bvh[stack[--sp]];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                float t_tri, u_tri, v_tri;
                if (triangles[i].intersectBaricentric(localRay, t_tri, u_tri, v_tri) && t_tri > 0.001f && t_tri < maxDist) {
                    return true;
                }
            }
            continue;
        }

        for (int child = node.left; child <= node.left + 1; ++child) {
            if (bvh[child].box.intersect(localRay, tNear, tFar) && tNear <= maxDist) {
                stack[sp++] = child;
            }
        }
    }
    return false;
}

int Mesh::intersectPacket(const RayPacket4& packet, int laneMask, float tBest[4], HitRecord hits[4]) const {
    if (bvh.empty() || laneMask == 0) return 0;

    // Cada entrada da pilha guarda o no e quais raios ainda podem acertar algo dentro dele.
    struct Entry { int node; int mask; };
    Entry stack[BVH_STACK_SIZE];
    int sp = 0;
    stack[sp++] = { 0, laneMask };

    int hitMask = 0;
    while (sp > 0) {
        const Entry e = stack[--sp];
        const BVHNode& node = bvh[e.node];
        const __m128 best = _mm_loadu_ps(tBest);

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                const Triangle& tri = triangles[i];
                __m128 t, u, v;
                int m = intersectTriangle4(glm::vec3(tri.v0.position), tri.e1, tri.e2, packet,
                                           _mm_loadu_ps(tBest), t, u, v) & e.mask;
                if (!m) continue;
                alignas(16) float ts[4], us[4], vs[4];
                _mm_store_ps(ts, t); _mm_store_ps(us, u); _mm_store_ps(vs, v);
                for (int l = 0; l < 4; ++l) {
                    if (m & (1 << l)) {
                        tBest[l] = ts[l];
                        hits[l].t = ts[l];
                        hits[l].hitTriangle = &tri;
                        hits[l].u = us[l];
                        hits[l].v = vs[l];
                        hitMask |= 1 << l;
                    }
                }
            }
            continue;
        }

        __m128 tnA, tnB;
        const int mA = intersectBox4(bvh[node.left].box, packet, best, tnA) & e.mask;
        const int mB = intersectBox4(bvh[node.left + 1].box, packet, best, tnB) & e.mask;
        if (mA && mB) {
            // visita primeiro o filho em que os raios ativos entram mais cedo
            alignas(16) float a[4], b[4];
            _mm_store_ps(a, tnA); _mm_store_ps(b, tnB);
            float minA = FLT_MAX, minB = FLT_MAX;
            for (int l = 0; l < 4; ++l) {
                if (mA & (1 << l)) minA = std::min(minA, a[l]);
                if (mB & (1 << l)) minB = std::min(minB, b[l]);
            }
            if (minA <= minB) { stack[sp++] = { node.left + 1, mB }; stack[sp++] = { node.left, mA }; }
            else              { stack[sp++] = { node.left, mA };     stack[sp++] = { node.left + 1, mB }; }
        }
        else if (mA) stack[sp++] = { node.left, mA };
        else if (mB) stack[sp++] = { node.left + 1, mB };
    }
    return hitMask;
}

int Mesh::occludedPacket(const RayPacket4& packet, int laneMask, __m128 maxDist) const {
    if (bvh.empty() || laneMask == 0) return 0;

    struct Entry { int node; int mask; };
    Entry stack[BVH_STACK_SIZE];
    int sp = 0;
    stack[sp++] = { 0, laneMask };

    int blocked = 0; // raios ja resolvidos (bloqueados): nao precisam de mais testes
    while (sp > 0) {
        const Entry e = stack[--sp];
        const int active = e.mask & ~blocked;
        if (!active) continue;
        const BVHNode& node = bvh[e.node];

        if (node.count > 0) {
            for (int i = node.left; i < node.left + node.count; ++i) {
                const Triangle& tri = triangles[i];
                __m128 t, u, v;
                // mesmo criterio de intersectAny: 0.001 < t < maxDist
                blocked |= intersectTriangle4(glm::vec3(tri.v0.position), tri.e1, tri.e2, packet, maxDist, t, u, v) & active;
                if ((laneMask & ~blocked) == 0) return blocked;
            }
            continue;
        }

        __m128 tn;
        const int mA = intersectBox4(bvh[node.left].box, packet, maxDist, tn) & active;
        const int mB = intersectBox4(bvh[node.left + 1].box, packet, maxDist, tn) & active;
        if (mA) stack[sp++] = { node.left, mA };
        if (mB) stack[sp++] = { node.left + 1, mB };
    }
    return blocked;
}

glm::vec3 Mesh::getNormalFromHit(const HitRecord& hit, const glm::vec3& Pi) const {
    if (!hit.hitTriangle) return glm::vec3(0.0f);

    // normal do triangulo ja pre-calculada; so transforma se a malha tiver model != identidade
    const glm::vec3& nLocal = hit.hitTriangle->nLocal;
    return isIdentity ? nLocal : glm::normalize(this->normalMatrix * nLocal);
}

AABB Mesh::getAABB() const {
    return boundingBox;
}

void Mesh::updateAABB() {
    if (triangles.empty()) return;

    boundingBox.min = glm::vec3(std::numeric_limits<float>::max());
    boundingBox.max = glm::vec3(std::numeric_limits<float>::lowest());

    for (const auto& tri : triangles) {
        boundingBox.min = glm::min(boundingBox.min, glm::vec3(tri.v0.position));
        boundingBox.max = glm::max(boundingBox.max, glm::vec3(tri.v0.position));

        boundingBox.min = glm::min(boundingBox.min, glm::vec3(tri.v1.position));
        boundingBox.max = glm::max(boundingBox.max, glm::vec3(tri.v1.position));

        boundingBox.min = glm::min(boundingBox.min, glm::vec3(tri.v2.position));
        boundingBox.max = glm::max(boundingBox.max, glm::vec3(tri.v2.position));
    }
}

glm::vec3 Mesh::getDiffuseColor(const HitRecord& hit) const {
    if (hasTexture && texture) {
        const int texWidth = texture->width;
        const int texHeight = texture->height;
        const unsigned char* textureData = texture->data.data();
        const Triangle* tri = hit.hitTriangle;
        float w = 1.0f - hit.u - hit.v;
        glm::vec2 uv = w * tri->uv0 + hit.u * tri->uv1 + hit.v * tri->uv2;

        float u_wrapped = uv.x - std::floor(uv.x);
        float v_wrapped = uv.y - std::floor(uv.y);

        int x = static_cast<int>(u_wrapped * (texWidth - 1));
        int y = static_cast<int>(v_wrapped * (texHeight - 1));

        int idx = (y * texWidth + x) * 3;

        return glm::vec3(
            textureData[idx] / 255.0f,
            textureData[idx + 1] / 255.0f,
            textureData[idx + 2] / 255.0f
        );
    }
    
    return this->K_diffuse;
}

void Mesh::loadTexture(const std::string& path) {
    texture = loadTextureCached(path);

    if (texture) {
        hasTexture = true;
    }
    else {
        std::cerr << "Erro ao carregar textura: " << path << std::endl;
        hasTexture = false;
    }
}

void Mesh::loadFromObj(const std::string& path) {
    tinyobj::attrib_t attrib;
    std::vector<tinyobj::shape_t> shapes;
    std::vector<tinyobj::material_t> materials;
    std::string warn, err;

    if (!tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err, path.c_str())) {
        std::cerr << "Erro ao carregar OBJ: " << err << std::endl;
        return;
    }

    this->triangles.clear();

    for (const auto& shape : shapes) {
        for (size_t f = 0; f < shape.mesh.num_face_vertices.size(); f++) {
            tinyobj::index_t idx0 = shape.mesh.indices[3 * f + 0];
            tinyobj::index_t idx1 = shape.mesh.indices[3 * f + 1];
            tinyobj::index_t idx2 = shape.mesh.indices[3 * f + 2];

            Point p0(attrib.vertices[3 * idx0.vertex_index + 0], attrib.vertices[3 * idx0.vertex_index + 1], attrib.vertices[3 * idx0.vertex_index + 2]);
            Point p1(attrib.vertices[3 * idx1.vertex_index + 0], attrib.vertices[3 * idx1.vertex_index + 1], attrib.vertices[3 * idx1.vertex_index + 2]);
            Point p2(attrib.vertices[3 * idx2.vertex_index + 0], attrib.vertices[3 * idx2.vertex_index + 1], attrib.vertices[3 * idx2.vertex_index + 2]);

            glm::vec2 uv0(0), uv1(0), uv2(0);
            if (idx0.texcoord_index >= 0) {
                uv0 = { attrib.texcoords[2 * idx0.texcoord_index + 0], attrib.texcoords[2 * idx0.texcoord_index + 1] };
                uv1 = { attrib.texcoords[2 * idx1.texcoord_index + 0], attrib.texcoords[2 * idx1.texcoord_index + 1] };
                uv2 = { attrib.texcoords[2 * idx2.texcoord_index + 0], attrib.texcoords[2 * idx2.texcoord_index + 1] };
            }

            this->triangles.push_back(Triangle(p0, p1, p2, uv0, uv1, uv2,
                glm::vec3(0.1f), glm::vec3(1.0f), glm::vec3(0.5f), 32.0f));
        }
    }
    this->updateAABB();
    this->rebuildBVH();
}

AABB Mesh::getWorldAABB() const {
    if (this->model == glm::mat4(1.0f)) return boundingBox;

    glm::vec3 corners[8] = {
        {boundingBox.min.x, boundingBox.min.y, boundingBox.min.z},
        {boundingBox.max.x, boundingBox.min.y, boundingBox.min.z},
        {boundingBox.min.x, boundingBox.max.y, boundingBox.min.z},
        {boundingBox.max.x, boundingBox.max.y, boundingBox.min.z},
        {boundingBox.min.x, boundingBox.min.y, boundingBox.max.z},
        {boundingBox.max.x, boundingBox.min.y, boundingBox.max.z},
        {boundingBox.min.x, boundingBox.max.y, boundingBox.max.z},
        {boundingBox.max.x, boundingBox.max.y, boundingBox.max.z}
    };

    AABB worldBox;
    for (int i = 0; i < 8; i++) {
        glm::vec3 worldCorner = glm::vec3(this->model * glm::vec4(corners[i], 1.0f));

        worldBox.min = glm::min(worldBox.min, worldCorner);
        worldBox.max = glm::max(worldBox.max, worldCorner);
    }
    return worldBox;
}