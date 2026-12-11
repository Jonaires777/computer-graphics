#include "model/Objects/Mesh.h"
#include "operations/Operations.h"
#define STB_IMAGE_IMPLEMENTATION
#define TINYOBJLOADER_IMPLEMENTATION

#include <stb_image/stb_image.h>
#include <tiny_obj_loader/tiny_obj_loader.h>

#include <algorithm>
#include <limits>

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
    if (hasTexture && textureData) {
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
    if (textureData) {
        stbi_image_free(textureData);
    }

    stbi_set_flip_vertically_on_load(true);
    textureData = stbi_load(path.c_str(), &texWidth, &texHeight, &texChannels, 3);

    if (textureData) {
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