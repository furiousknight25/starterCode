#pragma once

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <stb_image.h>

#include "renderlib/GLHandles.hpp"

namespace renderlib {

/// Interleaved 32-byte vertex sent to shaders at layout(location = 0, 1, 2).
struct Vertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec2 texCoord{0.0f};
};
static_assert(sizeof(Vertex) == 32, "Vertex must remain tightly packed 32 bytes");

struct MaterialDef {
    std::string name;
    glm::vec3 diffuse{1.0f};
    glm::vec3 specular{0.5f};
    float shininess = 32.0f;
    float alpha = 1.0f;
    glm::vec2 albedoUVScale{1.0f, 1.0f};
    std::string colorMapPath;
    bool hasMapD = false;
};

struct SubMeshDef {
    std::string objectName;
    int vertexOffset = 0;
    int vertexCount = 0;
    int materialIndex = 0;
    int paintSlot = -1;
    bool visible = true;
    bool paintable = true;
};

struct SceneMeshCPU {
    std::vector<Vertex> vertices;
    std::vector<MaterialDef> materials;
    std::vector<SubMeshDef> subMeshes;
};

struct MaterialGPU {
    MaterialDef def;
    GLTexture albedoTex;
    bool usesTransparency = false;
};

struct SceneMeshGPU {
    GLVertexArray vao;
    GLBuffer vbo;
    std::vector<SubMeshDef> subMeshes;
    std::vector<MaterialGPU> materials;
};

inline GLTexture createSolidTextureRGBA8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    GLTexture tex;
    tex.create();
    const uint8_t pixel[4] = {r, g, b, a};
    glBindTexture(GL_TEXTURE_2D, tex.id());
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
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
                             bool respectAlpha,
                             GLTexture& outTex,
                             bool& outHasPartialAlpha,
                             std::string& outError) {
    outHasPartialAlpha = false;
    stbi_set_flip_vertically_on_load(1);

    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(imagePath.c_str(), &w, &h, &ch, 4);
    if (!pixels) {
        outError = "stb_image failed to load texture: " + imagePath;
        return false;
    }

    const int pixelCount = w * h;
    if (respectAlpha) {
        int visibleCount = 0;
        int translucentCount = 0;
        uint8_t maxAlpha = 0;
        for (int i = 0; i < pixelCount; ++i) {
            const uint8_t a = pixels[i * 4 + 3];
            maxAlpha = std::max(maxAlpha, a);
            if (a > 16) {
                ++visibleCount;
                if (a < 235) {
                    ++translucentCount;
                }
            }
        }
        // Binary cutouts (fences/signs) stay in opaque alpha-discard pass; glass stays blended.
        outHasPartialAlpha = (visibleCount == 0) || (maxAlpha < 252) ||
                             (static_cast<float>(translucentCount) / static_cast<float>(visibleCount) > 0.35f);
    } else {
        for (int i = 0; i < pixelCount; ++i) {
            pixels[i * 4 + 3] = 255;
        }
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

inline void setMaterialsTextureFilter(SceneMeshGPU& gpu, bool nearestFilter) {
    const GLint minFilter = nearestFilter ? GL_NEAREST : GL_LINEAR_MIPMAP_LINEAR;
    const GLint magFilter = nearestFilter ? GL_NEAREST : GL_LINEAR;
    for (auto& mat : gpu.materials) {
        if (mat.albedoTex.valid()) {
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minFilter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magFilter);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

namespace detail {

inline bool parseMtlFile(const std::string& mtlPath,
                         std::vector<MaterialDef>& ioMaterials,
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
            if (!name.empty() && name.back() == '\r') name.pop_back();
            currentMat = static_cast<int>(ioMaterials.size());
            ioMatMap[name] = currentMat;
            MaterialDef mat;
            mat.name = name;
            ioMaterials.push_back(std::move(mat));
        } else if (currentMat < 0) {
            continue;
        } else {
            MaterialDef& mat = ioMaterials[static_cast<size_t>(currentMat)];
            if (cmd == "Kd") {
                iss >> mat.diffuse.r >> mat.diffuse.g >> mat.diffuse.b;
            } else if (cmd == "Ks") {
                iss >> mat.specular.r >> mat.specular.g >> mat.specular.b;
            } else if (cmd == "Ns") {
                iss >> mat.shininess;
                if (mat.shininess <= 0.001f) {
                    mat.specular = glm::vec3(0.0f);
                    mat.shininess = 1.0f;
                }
            } else if (cmd == "d") {
                iss >> mat.alpha;
            } else if (cmd == "map_d") {
                mat.hasMapD = true;
            } else if (cmd == "map_Kd") {
                std::string tok;
                iss >> std::ws;
                if (iss.peek() == '-') {
                    iss >> tok;
                    if (tok == "-s") {
                        float sx = 1.0f, sy = 1.0f, sz = 1.0f;
                        iss >> sx >> sy >> sz;
                        mat.albedoUVScale = glm::vec2(sx, sy);
                    }
                    iss >> std::ws;
                }
                std::string texFile;
                std::getline(iss, texFile);
                if (!texFile.empty() && texFile.back() == '\r') texFile.pop_back();
                if (!texFile.empty()) {
                    mat.colorMapPath = (mtlDir / texFile).lexically_normal().string();
                }
            }
        }
    }
    return true;
}

inline bool parseFaceCorner(const char* tok, int& v, int& vt, int& vn) {
    v = vt = vn = 0;
    if (std::sscanf(tok, "%d/%d/%d", &v, &vt, &vn) == 3) return true;
    if (std::sscanf(tok, "%d//%d", &v, &vn) == 2) return true;
    if (std::sscanf(tok, "%d/%d", &v, &vt) == 2) return true;
    return std::sscanf(tok, "%d", &v) == 1;
}

} // namespace detail

/// Simple raw Wavefront .obj + .mtl loader grouping draws per object ('o') and material ('usemtl').
inline bool parseObjScene(const std::string& objPath,
                          SceneMeshCPU& outMesh,
                          std::string& outError) {
    std::ifstream ifs(objPath);
    if (!ifs.is_open()) {
        outError = "Failed to open OBJ file: " + objPath;
        return false;
    }

    outMesh = SceneMeshCPU{};
    MaterialDef fallbackMat;
    fallbackMat.name = "__default__";
    outMesh.materials.push_back(fallbackMat);

    std::unordered_map<std::string, int> matMap{{"__default__", 0}};
    std::unordered_map<std::string, int> objectSlotMap;
    const std::filesystem::path objDir = std::filesystem::path(objPath).parent_path();

    std::vector<glm::vec3> positions;
    std::vector<glm::vec2> texCoords;
    std::vector<glm::vec3> normals;

    std::string curObject = "default";
    int curMatIdx = 0;
    int curSlot = 0;
    objectSlotMap[curObject] = curSlot;
    int nextSlot = 1;
    int activeSubMesh = -1;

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
            if (!mtlRel.empty() && mtlRel.back() == '\r') mtlRel.pop_back();
            detail::parseMtlFile((objDir / mtlRel).lexically_normal().string(), outMesh.materials, matMap);
        } else if (cmd == "o") {
            std::getline(iss >> std::ws, curObject);
            if (!curObject.empty() && curObject.back() == '\r') curObject.pop_back();
            auto it = objectSlotMap.find(curObject);
            curSlot = (it != objectSlotMap.end()) ? it->second : (objectSlotMap[curObject] = nextSlot++);
            activeSubMesh = -1;
        } else if (cmd == "usemtl") {
            std::string matName;
            std::getline(iss >> std::ws, matName);
            if (!matName.empty() && matName.back() == '\r') matName.pop_back();
            auto it = matMap.find(matName);
            curMatIdx = (it != matMap.end()) ? it->second : 0;
            activeSubMesh = -1;
        } else if (cmd == "f") {
            std::string c0, c1, c2;
            if (!(iss >> c0 >> c1 >> c2)) {
                continue;
            }
            if (activeSubMesh < 0) {
                SubMeshDef sm;
                sm.objectName = curObject;
                sm.vertexOffset = static_cast<int>(outMesh.vertices.size());
                sm.materialIndex = curMatIdx;
                sm.paintSlot = curSlot;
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
                if (vti > 0 && vti <= static_cast<int>(texCoords.size())) {
                    vert.texCoord = texCoords[static_cast<size_t>(vti - 1)];
                }
                if (vni > 0 && vni <= static_cast<int>(normals.size())) {
                    vert.normal = glm::normalize(normals[static_cast<size_t>(vni - 1)]);
                }
                outMesh.vertices.push_back(vert);
                outMesh.subMeshes[static_cast<size_t>(activeSubMesh)].vertexCount += 1;
            }
        }
    }

    if (outMesh.vertices.empty()) {
        outError = "OBJ file produced zero vertices: " + objPath;
        return false;
    }
    return !outMesh.subMeshes.empty();
}

/// Step 2 of asset setup: upload one VAO + VBO and all material textures to OpenGL.
inline bool uploadSceneMeshGPU(const SceneMeshCPU& cpuMesh,
                               bool nearestFilter,
                               SceneMeshGPU& outGpu,
                               std::string& outError) {
    outGpu = SceneMeshGPU{};
    outGpu.subMeshes = cpuMesh.subMeshes;

    outGpu.vao.create();
    outGpu.vbo.create();

    glBindVertexArray(outGpu.vao.id());
    glBindBuffer(GL_ARRAY_BUFFER, outGpu.vbo.id());
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(cpuMesh.vertices.size() * sizeof(Vertex)),
                 cpuMesh.vertices.data(),
                 GL_STATIC_DRAW);

    // Connect Vertex fields to shader layout(location = 0, 1, 2).
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, texCoord)));

    glBindVertexArray(0);

    outGpu.materials.reserve(cpuMesh.materials.size());
    for (const auto& matDef : cpuMesh.materials) {
        MaterialGPU matGpu;
        matGpu.def = matDef;
        // Blender exports "Ns 0" before "Ks 0.5"; keep Ns <= 1.5 strictly matte regardless of line order.
        if (matGpu.def.shininess <= 1.5f) {
            matGpu.def.specular = glm::vec3(0.0f);
        }
        bool partialAlpha = false;
        const bool respectAlpha = matDef.hasMapD || (matDef.alpha < 0.99f);
        if (!matDef.colorMapPath.empty()) {
            std::string texErr;
            if (!loadTextureRGBA8(matDef.colorMapPath, nearestFilter, respectAlpha,
                                  matGpu.albedoTex, partialAlpha, texErr)) {
                matGpu.albedoTex = createSolidTextureRGBA8(
                    static_cast<uint8_t>(std::clamp(matDef.diffuse.r, 0.0f, 1.0f) * 255.0f),
                    static_cast<uint8_t>(std::clamp(matDef.diffuse.g, 0.0f, 1.0f) * 255.0f),
                    static_cast<uint8_t>(std::clamp(matDef.diffuse.b, 0.0f, 1.0f) * 255.0f),
                    255);
            }
        } else {
            matGpu.albedoTex = createSolidTextureRGBA8(255, 255, 255, 255);
        }
        matGpu.usesTransparency = respectAlpha && (partialAlpha || (matDef.alpha < 0.99f));
        outGpu.materials.push_back(std::move(matGpu));
    }

    for (auto& sm : outGpu.subMeshes) {
        if (sm.materialIndex >= 0 && sm.materialIndex < static_cast<int>(outGpu.materials.size())) {
            if (outGpu.materials[static_cast<size_t>(sm.materialIndex)].usesTransparency) {
                sm.paintable = false;
            }
        }
    }

    (void)outError;
    return true;
}

} // namespace renderlib
