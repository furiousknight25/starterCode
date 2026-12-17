#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <stb_image.h>

#include "renderlib/GLHandles.hpp"

namespace renderlib {

/// Interleaved 32-byte vertex matching layout(location = 0, 1, 2) in every shader.
struct Vertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec2 texCoord{0.0f};
};
static_assert(sizeof(Vertex) == 32, "Vertex must remain tightly packed 32 bytes");

/// Basic Blinn-Phong material parsed from .mtl plus its uploaded OpenGL albedo texture.
struct Material {
    std::string name;
    glm::vec3 diffuse{1.0f};
    glm::vec3 specular{0.5f};
    float shininess = 32.0f;
    std::string texturePath;
    GLTexture albedoTex;
};

/// Contiguous range of triangles in SceneMesh::vertices sharing one object and material.
/// Each distinct OBJ object ('o') owns a PaintAtlas tile slot so [0..1] UVs never overlap.
struct SubMesh {
    std::string objectName;
    int vertexOffset = 0;
    int vertexCount = 0;
    int materialIndex = 0;
    int paintSlot = 0;
};

/// Complete CPU + GPU representation of an imported .obj/.mtl scene.
struct SceneMesh {
    std::vector<Vertex> vertices;
    std::vector<Material> materials;
    std::vector<SubMesh> subMeshes;
    GLVertexArray vao;
    GLBuffer vbo;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    int paintSlotCount = 0;
};

/// 1x1 white fallback texture so untextured materials still work with (texColor * uBaseDiffuse).
inline GLTexture createWhiteTextureRGBA8() {
    GLTexture tex;
    tex.create();
    const uint8_t white[4] = {255, 255, 255, 255};
    glBindTexture(GL_TEXTURE_2D, tex.id());
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

/// Loads PNG/JPG pixels via stb_image and uploads them as an sRGB OpenGL texture.
inline bool loadTextureRGBA8(const std::string& imagePath,
                             bool nearestFilter,
                             GLTexture& outTex,
                             std::string& outError) {
    // OpenGL UVs start at bottom-left, whereas image files start at top-left.
    stbi_set_flip_vertically_on_load(1);

    int w = 0;
    int h = 0;
    int ch = 0;
    unsigned char* pixels = stbi_load(imagePath.c_str(), &w, &h, &ch, 4);
    if (!pixels) {
        outError = "stb_image failed to load texture: " + imagePath;
        return false;
    }

    outTex.create();
    glBindTexture(GL_TEXTURE_2D, outTex.id());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nearestFilter ? GL_NEAREST : GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nearestFilter ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);

    stbi_image_free(pixels);
    return true;
}

inline void setMaterialsTextureFilter(SceneMesh& mesh, bool nearestFilter) {
    const GLint minFilter = nearestFilter ? GL_NEAREST : GL_LINEAR_MIPMAP_LINEAR;
    const GLint magFilter = nearestFilter ? GL_NEAREST : GL_LINEAR;
    for (auto& mat : mesh.materials) {
        if (mat.albedoTex.valid()) {
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minFilter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magFilter);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

namespace detail {

inline void trimCr(std::string& s) {
    if (!s.empty() && s.back() == '\r') {
        s.pop_back();
    }
}

/// Parses basic Blinn-Phong properties (Kd, Ks, Ns, map_Kd) from an .mtl file.
inline bool parseMtlFile(const std::string& mtlPath,
                         std::vector<Material>& ioMaterials,
                         std::unordered_map<std::string, int>& ioMatMap) {
    std::ifstream ifs(mtlPath);
    if (!ifs.is_open()) {
        return false;
    }

    const std::filesystem::path mtlDir = std::filesystem::path(mtlPath).parent_path();
    int currentMat = -1;
    std::string line;

    while (std::getline(ifs, line)) {
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd) || cmd[0] == '#') {
            continue;
        }

        if (cmd == "newmtl") {
            std::string name;
            std::getline(iss >> std::ws, name);
            trimCr(name);
            currentMat = static_cast<int>(ioMaterials.size());
            ioMatMap[name] = currentMat;
            Material mat;
            mat.name = name;
            ioMaterials.push_back(std::move(mat));
        } else if (currentMat >= 0) {
            Material& mat = ioMaterials[static_cast<size_t>(currentMat)];
            if (cmd == "Kd") {
                iss >> mat.diffuse.r >> mat.diffuse.g >> mat.diffuse.b;
            } else if (cmd == "Ks") {
                iss >> mat.specular.r >> mat.specular.g >> mat.specular.b;
            } else if (cmd == "Ns") {
                iss >> mat.shininess;
                mat.shininess = std::max(1.0f, mat.shininess);
            } else if (cmd == "map_Kd") {
                std::string texFile;
                std::getline(iss >> std::ws, texFile);
                trimCr(texFile);
                if (!texFile.empty()) {
                    mat.texturePath = (mtlDir / texFile).lexically_normal().string();
                }
            }
        }
    }
    return true;
}

/// Splits an OBJ face token ("v", "v/vt", "v//vn", or "v/vt/vn") into 1-based indices.
inline bool parseFaceCorner(const char* tok, int& v, int& vt, int& vn) {
    v = vt = vn = 0;
    if (std::sscanf(tok, "%d/%d/%d", &v, &vt, &vn) == 3) return true;
    if (std::sscanf(tok, "%d//%d", &v, &vn) == 2) return true;
    if (std::sscanf(tok, "%d/%d", &v, &vt) == 2) return true;
    return std::sscanf(tok, "%d", &v) == 1;
}

} // namespace detail

/// Step 1 of asset setup: parse a triangulated .obj (+ optional .mtl) into CPU vertex/submesh arrays.
inline bool parseObjScene(const std::string& objPath,
                          SceneMesh& outMesh,
                          std::string& outError) {
    std::ifstream ifs(objPath);
    if (!ifs.is_open()) {
        outError = "Failed to open OBJ file: " + objPath;
        return false;
    }

    outMesh = SceneMesh{};
    Material fallbackMat;
    fallbackMat.name = "__default__";
    outMesh.materials.push_back(std::move(fallbackMat));

    std::unordered_map<std::string, int> matMap{{"__default__", 0}};
    std::unordered_map<std::string, int> objectSlotMap;
    const std::filesystem::path objDir = std::filesystem::path(objPath).parent_path();

    // OBJ files store positions, UVs, and normals in shared 1-based pools indexed by 'f'.
    std::vector<glm::vec3> positions;
    std::vector<glm::vec2> texCoords;
    std::vector<glm::vec3> normals;

    std::string curObject = "default";
    int curMatIdx = 0;
    int nextSlot = 0;
    int activeSubMesh = -1;

    glm::vec3 bMin(std::numeric_limits<float>::max());
    glm::vec3 bMax(std::numeric_limits<float>::lowest());

    std::string line;
    while (std::getline(ifs, line)) {
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd) || cmd[0] == '#') {
            continue;
        }

        if (cmd == "v") {
            glm::vec3 p(0.0f);
            iss >> p.x >> p.y >> p.z;
            positions.push_back(p);
        } else if (cmd == "vt") {
            glm::vec2 uv(0.0f);
            iss >> uv.x >> uv.y;
            texCoords.push_back(uv);
        } else if (cmd == "vn") {
            glm::vec3 n(0.0f, 1.0f, 0.0f);
            iss >> n.x >> n.y >> n.z;
            normals.push_back(n);
        } else if (cmd == "mtllib") {
            std::string mtlRel;
            std::getline(iss >> std::ws, mtlRel);
            detail::trimCr(mtlRel);
            detail::parseMtlFile((objDir / mtlRel).lexically_normal().string(), outMesh.materials, matMap);
        } else if (cmd == "o") {
            std::getline(iss >> std::ws, curObject);
            detail::trimCr(curObject);
            activeSubMesh = -1;
        } else if (cmd == "usemtl") {
            std::string matName;
            std::getline(iss >> std::ws, matName);
            detail::trimCr(matName);
            auto it = matMap.find(matName);
            curMatIdx = (it != matMap.end()) ? it->second : 0;
            activeSubMesh = -1;
        } else if (cmd == "f") {
            std::string c0, c1, c2;
            if (!(iss >> c0 >> c1 >> c2)) {
                continue;
            }
            if (activeSubMesh < 0) {
                auto [slotIt, inserted] = objectSlotMap.emplace(curObject, nextSlot);
                if (inserted) {
                    ++nextSlot;
                }
                SubMesh sm;
                sm.objectName = curObject;
                sm.vertexOffset = static_cast<int>(outMesh.vertices.size());
                sm.materialIndex = curMatIdx;
                sm.paintSlot = slotIt->second;
                activeSubMesh = static_cast<int>(outMesh.subMeshes.size());
                outMesh.subMeshes.push_back(std::move(sm));
            }
            const char* corners[3] = {c0.c_str(), c1.c_str(), c2.c_str()};
            for (const char* tok : corners) {
                int vi = 0, vti = 0, vni = 0;
                if (!detail::parseFaceCorner(tok, vi, vti, vni) || vi <= 0 ||
                    vi > static_cast<int>(positions.size())) {
                    continue;
                }
                Vertex vert;
                vert.position = positions[static_cast<size_t>(vi - 1)];
                bMin = glm::min(bMin, vert.position);
                bMax = glm::max(bMax, vert.position);
                if (vti > 0 && vti <= static_cast<int>(texCoords.size())) {
                    vert.texCoord = texCoords[static_cast<size_t>(vti - 1)];
                }
                if (vni > 0 && vni <= static_cast<int>(normals.size())) {
                    const glm::vec3 n = normals[static_cast<size_t>(vni - 1)];
                    if (glm::dot(n, n) > 1e-8f) {
                        vert.normal = glm::normalize(n);
                    }
                }
                outMesh.vertices.push_back(vert);
                outMesh.subMeshes[static_cast<size_t>(activeSubMesh)].vertexCount += 1;
            }
        }
    }

    if (outMesh.vertices.empty() || outMesh.subMeshes.empty()) {
        outError = "OBJ file produced zero triangles: " + objPath;
        return false;
    }

    outMesh.boundsMin = bMin;
    outMesh.boundsMax = bMax;
    outMesh.paintSlotCount = nextSlot;
    return true;
}

/// Step 2 of asset setup: upload one VAO + VBO and each material's albedo texture to OpenGL.
inline bool uploadSceneToGPU(SceneMesh& mesh, bool nearestFilter, std::string& outError) {
    if (mesh.vertices.empty()) {
        outError = "uploadSceneToGPU called with empty vertex buffer";
        return false;
    }

    mesh.vao.create();
    mesh.vbo.create();

    glBindVertexArray(mesh.vao.id());
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo.id());
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(mesh.vertices.size() * sizeof(Vertex)),
                 mesh.vertices.data(),
                 GL_STATIC_DRAW);

    // Connect interleaved Vertex fields to shader layout(location = 0, 1, 2).
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, texCoord)));

    glBindVertexArray(0);

    for (auto& mat : mesh.materials) {
        std::string texErr;
        if (mat.texturePath.empty() || !loadTextureRGBA8(mat.texturePath, nearestFilter, mat.albedoTex, texErr)) {
            mat.albedoTex = createWhiteTextureRGBA8();
        }
    }

    return true;
}

} // namespace renderlib
