#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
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

/// Interleaved 32-byte GPU vertex layout (locations 0, 1, 2).
struct Vertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec2 texCoord{0.0f};
};
static_assert(sizeof(Vertex) == 32, "Vertex must remain tightly packed 32 bytes");

struct AABB {
    glm::vec3 min{0.0f};
    glm::vec3 max{0.0f};
};

struct MaterialDef {
    std::string name;
    glm::vec3 ambient{0.2f};
    glm::vec3 diffuse{0.8f};
    glm::vec3 specular{0.5f};
    float shininess = 32.0f;
    float alpha = 1.0f;
    glm::vec2 albedoUVScale{1.0f, 1.0f};
    std::string colorMapPath;
    std::string alphaMapPath;
    bool hasColorMap = false;
    bool hasAlphaMap = false;
};

struct SubMeshDef {
    std::string objectName;
    uint32_t indexOffset = 0;
    uint32_t indexCount = 0;
    int materialIndex = 0;
    AABB localBounds{};
    bool visible = true;
    bool paintable = true;
    bool foregroundProp = false;
    int paintSlot = -1;
};

struct SceneMeshCPU {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<MaterialDef> materials;
    std::vector<SubMeshDef> subMeshes;
    AABB globalBounds{};
};

struct MaterialGPU {
    MaterialDef def;
    GLTexture albedoTex;
    bool usesTransparency = false;
};

struct SceneMeshGPU {
    GLVertexArray vao;
    GLBuffer vbo;
    GLBuffer ebo;
    std::vector<SubMeshDef> subMeshes;
    std::vector<MaterialGPU> materials;
    AABB globalBounds{};
};

/// Parses a Wavefront .obj preserving 'o <name>' objects and Blender .mtl '-s' UV scales.
[[nodiscard]] bool parseObjWithObjects(const std::string& objPath,
                                       SceneMeshCPU& outMesh,
                                       std::string& outError);

/// Loads an image file (.png/.jpg) via stb_image into an sRGB GPU texture (with optional map_d alpha).
[[nodiscard]] bool loadTextureRGBA8(const std::string& colorPath,
                                    const std::string& alphaPath,
                                    bool nearestFilter,
                                    bool respectAlpha,
                                    GLTexture& outTex,
                                    bool& outHasPartialAlpha,
                                    std::string& outError);

/// Uploads parsed CPU mesh and loads its material textures onto the active OpenGL context.
[[nodiscard]] bool uploadSceneMeshGPU(const SceneMeshCPU& cpuMesh,
                                      bool nearestFilter,
                                      SceneMeshGPU& outGpu,
                                      std::string& outError);

/// Updates texture sampling filter (GL_NEAREST vs GL_LINEAR) across all loaded material textures.
void setMaterialsTextureFilter(SceneMeshGPU& gpu, bool nearestFilter);

/// Creates a 1x1 solid RGBA8 texture (useful as default fallback albedo).
GLTexture createSolidTextureRGBA8(uint8_t r, uint8_t g, uint8_t b, uint8_t a);

namespace detail {

inline std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

inline std::vector<std::string> splitWhitespace(const std::string& s) {
    std::istringstream iss(s);
    std::vector<std::string> tokens;
    std::string tok;
    while (iss >> tok) {
        tokens.push_back(tok);
    }
    return tokens;
}

inline bool tryParseFloat(const std::string& s, float& out) {
    if (s.empty()) {
        return false;
    }
    char* end = nullptr;
    const float val = std::strtof(s.c_str(), &end);
    if (end == s.c_str()) {
        return false;
    }
    out = val;
    return true;
}

inline bool parseMapDirective(const std::vector<std::string>& tokens,
                              const std::filesystem::path& baseDir,
                              std::string& outPath,
                              glm::vec2* outScale) {
    if (tokens.size() < 2) {
        return false;
    }

    size_t idx = 1;
    while (idx < tokens.size()) {
        const std::string& t = tokens[idx];
        if (t == "-s" && idx + 3 < tokens.size()) {
            if (outScale) {
                float sx = outScale->x;
                float sy = outScale->y;
                if (tryParseFloat(tokens[idx + 1], sx) && tryParseFloat(tokens[idx + 2], sy)) {
                    outScale->x = sx;
                    outScale->y = sy;
                }
            }
            idx += 4;
        } else if ((t == "-o" || t == "-t") && idx + 3 < tokens.size()) {
            idx += 4;
        } else if (t == "-mm" && idx + 2 < tokens.size()) {
            idx += 3;
        } else if ((t == "-bm" || t == "-blendu" || t == "-blendv" ||
                    t == "-clamp" || t == "-imfchan" || t == "-texres") &&
                   idx + 1 < tokens.size()) {
            idx += 2;
        } else {
            break;
        }
    }

    if (idx >= tokens.size()) {
        return false;
    }

    // Rejoin any remaining tokens in case a filename had spaces.
    std::string rel = tokens[idx];
    for (size_t j = idx + 1; j < tokens.size(); ++j) {
        rel += " " + tokens[j];
    }

    std::filesystem::path resolved = std::filesystem::path(rel);
    if (!resolved.is_absolute()) {
        resolved = baseDir / resolved;
    }
    outPath = resolved.lexically_normal().string();
    return true;
}

inline bool parseMtlFile(const std::string& mtlPath,
                         std::vector<MaterialDef>& ioMaterials,
                         std::unordered_map<std::string, int>& ioMatMap) {
    std::ifstream ifs(mtlPath);
    if (!ifs.is_open()) {
        return false;
    }

    const std::filesystem::path mtlDir = std::filesystem::path(mtlPath).parent_path();
    int currentMat = -1;
    bool currentHasExplicitKd = false;
    bool currentMatte = false;

    std::string rawLine;
    while (std::getline(ifs, rawLine)) {
        const std::string line = trim(rawLine);
        if (line.empty() || line[0] == '#') {
            continue;
        }
        auto tokens = splitWhitespace(line);
        if (tokens.empty()) {
            continue;
        }
        const std::string& cmd = tokens[0];

        if (cmd == "newmtl" && tokens.size() >= 2) {
            std::string matName = line.substr(6);
            matName = trim(matName);

            MaterialDef mat;
            mat.name = matName;
            mat.diffuse = glm::vec3(1.0f);
            mat.ambient = glm::vec3(0.2f);
            mat.specular = glm::vec3(0.5f);
            mat.shininess = 32.0f;

            currentMat = static_cast<int>(ioMaterials.size());
            ioMatMap[matName] = currentMat;
            ioMaterials.push_back(std::move(mat));
            currentHasExplicitKd = false;
            currentMatte = false;
            continue;
        }

        if (currentMat < 0) {
            continue;
        }
        MaterialDef& mat = ioMaterials[static_cast<size_t>(currentMat)];

        if (cmd == "Ka" && tokens.size() >= 4) {
            mat.ambient = glm::vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
        } else if (cmd == "Kd" && tokens.size() >= 4) {
            mat.diffuse = glm::vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
            currentHasExplicitKd = true;
        } else if (cmd == "Ks" && tokens.size() >= 4) {
            if (!currentMatte) {
                mat.specular = glm::vec3(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
            }
        } else if (cmd == "Ns" && tokens.size() >= 2) {
            const float ns = std::stof(tokens[1]);
            if (ns <= 0.001f) {
                currentMatte = true;
                mat.specular = glm::vec3(0.0f);
                mat.shininess = 1.0f;
            } else {
                currentMatte = false;
                mat.shininess = std::max(2.0f, ns);
            }
        } else if (cmd == "d" && tokens.size() >= 2) {
            mat.alpha = std::stof(tokens[1]);
        } else if (cmd == "Tr" && tokens.size() >= 2) {
            mat.alpha = 1.0f - std::stof(tokens[1]);
        } else if (cmd == "illum" && tokens.size() >= 2) {
            int illum = std::stoi(tokens[1]);
            if (illum == 1) {
                mat.specular = glm::vec3(0.0f);
            }
        } else if (cmd == "map_Kd") {
            std::string texPath;
            glm::vec2 scale(1.0f);
            if (parseMapDirective(tokens, mtlDir, texPath, &scale)) {
                mat.colorMapPath = texPath;
                mat.albedoUVScale = scale;
                mat.hasColorMap = true;
                if (!currentHasExplicitKd) {
                    mat.diffuse = glm::vec3(1.0f);
                }
            }
        } else if (cmd == "map_d") {
            std::string alphaPath;
            if (parseMapDirective(tokens, mtlDir, alphaPath, nullptr)) {
                mat.alphaMapPath = alphaPath;
                mat.hasAlphaMap = true;
            }
        }
    }
    return true;
}

struct FaceVertexRef {
    int v = -1;
    int vt = -1;
    int vn = -1;
};

inline int resolveObjIndex(int rawIdx, int arraySize) {
    if (rawIdx > 0) {
        return rawIdx - 1;
    }
    if (rawIdx < 0) {
        return arraySize + rawIdx;
    }
    return -1;
}

inline FaceVertexRef parseFaceToken(const std::string& token, int vCount, int vtCount, int vnCount) {
    FaceVertexRef ref;
    const size_t firstSlash = token.find('/');
    if (firstSlash == std::string::npos) {
        ref.v = resolveObjIndex(std::stoi(token), vCount);
        return ref;
    }

    ref.v = resolveObjIndex(std::stoi(token.substr(0, firstSlash)), vCount);
    const size_t secondSlash = token.find('/', firstSlash + 1);
    if (secondSlash == std::string::npos) {
        std::string vtStr = token.substr(firstSlash + 1);
        if (!vtStr.empty()) {
            ref.vt = resolveObjIndex(std::stoi(vtStr), vtCount);
        }
        return ref;
    }

    std::string vtStr = token.substr(firstSlash + 1, secondSlash - firstSlash - 1);
    std::string vnStr = token.substr(secondSlash + 1);
    if (!vtStr.empty()) {
        ref.vt = resolveObjIndex(std::stoi(vtStr), vtCount);
    }
    if (!vnStr.empty()) {
        ref.vn = resolveObjIndex(std::stoi(vnStr), vnCount);
    }
    return ref;
}

struct VertexKey {
    int v = -1;
    int vt = -1;
    int vn = -1;
    int subMeshIdx = 0;

    bool operator==(const VertexKey& o) const {
        return v == o.v && vt == o.vt && vn == o.vn && subMeshIdx == o.subMeshIdx;
    }
};

struct VertexKeyHash {
    size_t operator()(const VertexKey& k) const {
        size_t h = std::hash<int>{}(k.v);
        h ^= std::hash<int>{}(k.vt) + 0x9e3779b9 + (h << 6) + (h >> 2);
        h ^= std::hash<int>{}(k.vn) + 0x9e3779b9 + (h << 6) + (h >> 2);
        h ^= std::hash<int>{}(k.subMeshIdx) + 0x9e3779b9 + (h << 6) + (h >> 2);
        return h;
    }
};

inline void expandBounds(AABB& box, const glm::vec3& p, bool& initialized) {
    if (!initialized) {
        box.min = p;
        box.max = p;
        initialized = true;
    } else {
        box.min = glm::min(box.min, p);
        box.max = glm::max(box.max, p);
    }
}

} // namespace detail

inline bool parseObjWithObjects(const std::string& objPath,
                                SceneMeshCPU& outMesh,
                                std::string& outError) {
    std::ifstream ifs(objPath);
    if (!ifs.is_open()) {
        outError = "Failed to open OBJ file: " + objPath;
        return false;
    }

    outMesh = SceneMeshCPU{};

    // Index 0 is always a safe fallback material.
    MaterialDef defaultMat;
    defaultMat.name = "__default__";
    defaultMat.diffuse = glm::vec3(0.8f);
    defaultMat.specular = glm::vec3(0.3f);
    outMesh.materials.push_back(defaultMat);

    std::unordered_map<std::string, int> matMap;
    matMap[defaultMat.name] = 0;

    const std::filesystem::path objDir = std::filesystem::path(objPath).parent_path();

    std::vector<glm::vec3> positions;
    std::vector<glm::vec2> texCoords;
    std::vector<glm::vec3> normals;

    std::string currentObjectName = "default";
    int currentMaterialIdx = 0;
    int activeSubMeshIdx = -1;

    struct SpanKey {
        std::string objName;
        int matIdx;
        bool operator==(const SpanKey& o) const {
            return matIdx == o.matIdx && objName == o.objName;
        }
    };
    struct SpanKeyHash {
        size_t operator()(const SpanKey& k) const {
            return std::hash<std::string>{}(k.objName) ^ (std::hash<int>{}(k.matIdx) << 1);
        }
    };

    std::unordered_map<SpanKey, int, SpanKeyHash> spanMap;
    std::unordered_map<std::string, int> objectPaintSlotMap;
    int nextPaintSlot = 0;

    // Collect triangle indices per submesh first, then flatten into one index buffer.
    struct TempSubMesh {
        SubMeshDef def;
        std::vector<uint32_t> indices;
        bool boundsInit = false;
    };
    std::vector<TempSubMesh> tempSubMeshes;
    std::unordered_map<detail::VertexKey, uint32_t, detail::VertexKeyHash> vertDedupe;

    auto ensureActiveSubMesh = [&]() -> int {
        if (activeSubMeshIdx >= 0 &&
            tempSubMeshes[static_cast<size_t>(activeSubMeshIdx)].def.objectName == currentObjectName &&
            tempSubMeshes[static_cast<size_t>(activeSubMeshIdx)].def.materialIndex == currentMaterialIdx) {
            return activeSubMeshIdx;
        }
        SpanKey key{currentObjectName, currentMaterialIdx};
        auto it = spanMap.find(key);
        if (it != spanMap.end()) {
            activeSubMeshIdx = it->second;
            return activeSubMeshIdx;
        }

        int paintSlot = -1;
        auto slotIt = objectPaintSlotMap.find(currentObjectName);
        if (slotIt != objectPaintSlotMap.end()) {
            paintSlot = slotIt->second;
        } else {
            paintSlot = nextPaintSlot++;
            objectPaintSlotMap[currentObjectName] = paintSlot;
        }

        TempSubMesh sm;
        sm.def.objectName = currentObjectName;
        sm.def.materialIndex = currentMaterialIdx;
        sm.def.paintSlot = paintSlot;
        sm.def.visible = true;
        sm.def.paintable = true;

        activeSubMeshIdx = static_cast<int>(tempSubMeshes.size());
        spanMap.emplace(std::move(key), activeSubMeshIdx);
        tempSubMeshes.push_back(std::move(sm));
        return activeSubMeshIdx;
    };

    std::string rawLine;
    while (std::getline(ifs, rawLine)) {
        const std::string line = detail::trim(rawLine);
        if (line.empty() || line[0] == '#') {
            continue;
        }
        auto tokens = detail::splitWhitespace(line);
        if (tokens.empty()) {
            continue;
        }
        const std::string& cmd = tokens[0];

        if (cmd == "v" && tokens.size() >= 4) {
            positions.emplace_back(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
        } else if (cmd == "vt" && tokens.size() >= 3) {
            texCoords.emplace_back(std::stof(tokens[1]), std::stof(tokens[2]));
        } else if (cmd == "vn" && tokens.size() >= 4) {
            normals.emplace_back(std::stof(tokens[1]), std::stof(tokens[2]), std::stof(tokens[3]));
        } else if (cmd == "mtllib" && tokens.size() >= 2) {
            std::string mtlRel = detail::trim(line.substr(6));
            std::filesystem::path mtlPath = std::filesystem::path(mtlRel);
            if (!mtlPath.is_absolute()) {
                mtlPath = objDir / mtlPath;
            }
            detail::parseMtlFile(mtlPath.lexically_normal().string(), outMesh.materials, matMap);
        } else if (cmd == "o" && tokens.size() >= 2) {
            currentObjectName = detail::trim(line.substr(1));
            activeSubMeshIdx = -1;
        } else if (cmd == "g" && tokens.size() >= 2 && currentObjectName == "default") {
            currentObjectName = detail::trim(line.substr(1));
            activeSubMeshIdx = -1;
        } else if (cmd == "usemtl" && tokens.size() >= 2) {
            std::string matName = detail::trim(line.substr(6));
            auto it = matMap.find(matName);
            currentMaterialIdx = (it != matMap.end()) ? it->second : 0;
            activeSubMeshIdx = -1;
        } else if (cmd == "f" && tokens.size() >= 4) {
            const int smIdx = ensureActiveSubMesh();
            TempSubMesh& sm = tempSubMeshes[static_cast<size_t>(smIdx)];

            std::vector<detail::FaceVertexRef> poly;
            poly.reserve(tokens.size() - 1);
            for (size_t i = 1; i < tokens.size(); ++i) {
                poly.push_back(detail::parseFaceToken(
                    tokens[i],
                    static_cast<int>(positions.size()),
                    static_cast<int>(texCoords.size()),
                    static_cast<int>(normals.size())));
            }

            for (size_t i = 1; i + 1 < poly.size(); ++i) {
                const detail::FaceVertexRef tri[3] = {poly[0], poly[i], poly[i + 1]};

                glm::vec3 fallbackNormal(0.0f, 0.0f, 1.0f);
                if (tri[0].vn < 0 || tri[1].vn < 0 || tri[2].vn < 0) {
                    if (tri[0].v >= 0 && tri[1].v >= 0 && tri[2].v >= 0 &&
                        tri[0].v < static_cast<int>(positions.size()) &&
                        tri[1].v < static_cast<int>(positions.size()) &&
                        tri[2].v < static_cast<int>(positions.size())) {
                        glm::vec3 e1 = positions[static_cast<size_t>(tri[1].v)] - positions[static_cast<size_t>(tri[0].v)];
                        glm::vec3 e2 = positions[static_cast<size_t>(tri[2].v)] - positions[static_cast<size_t>(tri[0].v)];
                        glm::vec3 n = glm::cross(e1, e2);
                        if (glm::length(n) > 1e-6f) {
                            fallbackNormal = glm::normalize(n);
                        }
                    }
                }

                for (int k = 0; k < 3; ++k) {
                    const detail::FaceVertexRef& r = tri[k];
                    if (r.v < 0 || r.v >= static_cast<int>(positions.size())) {
                        continue;
                    }
                    detail::VertexKey vkey{r.v, r.vt, r.vn, smIdx};
                    auto vIt = vertDedupe.find(vkey);
                    uint32_t vertIndex = 0;
                    if (vIt != vertDedupe.end()) {
                        vertIndex = vIt->second;
                    } else {
                        Vertex vert;
                        vert.position = positions[static_cast<size_t>(r.v)];
                        if (r.vt >= 0 && r.vt < static_cast<int>(texCoords.size())) {
                            vert.texCoord = texCoords[static_cast<size_t>(r.vt)];
                        }
                        if (r.vn >= 0 && r.vn < static_cast<int>(normals.size())) {
                            vert.normal = glm::normalize(normals[static_cast<size_t>(r.vn)]);
                        } else {
                            vert.normal = fallbackNormal;
                        }
                        vertIndex = static_cast<uint32_t>(outMesh.vertices.size());
                        outMesh.vertices.push_back(vert);
                        vertDedupe.emplace(vkey, vertIndex);
                    }
                    sm.indices.push_back(vertIndex);
                    detail::expandBounds(sm.def.localBounds, outMesh.vertices[vertIndex].position, sm.boundsInit);
                }
            }
        }
    }

    if (outMesh.vertices.empty()) {
        outError = "OBJ file produced zero vertices: " + objPath;
        return false;
    }

    bool globalInit = false;
    for (auto& sm : tempSubMeshes) {
        if (sm.indices.empty()) {
            continue;
        }
        sm.def.indexOffset = static_cast<uint32_t>(outMesh.indices.size());
        sm.def.indexCount = static_cast<uint32_t>(sm.indices.size());
        outMesh.indices.insert(outMesh.indices.end(), sm.indices.begin(), sm.indices.end());
        detail::expandBounds(outMesh.globalBounds, sm.def.localBounds.min, globalInit);
        detail::expandBounds(outMesh.globalBounds, sm.def.localBounds.max, globalInit);
        outMesh.subMeshes.push_back(sm.def);
    }

    return !outMesh.subMeshes.empty();
}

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

inline bool loadTextureRGBA8(const std::string& colorPath,
                             const std::string& alphaPath,
                             bool nearestFilter,
                             bool respectAlpha,
                             GLTexture& outTex,
                             bool& outHasPartialAlpha,
                             std::string& outError) {
    outHasPartialAlpha = false;
    stbi_set_flip_vertically_on_load(1);

    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(colorPath.c_str(), &w, &h, &ch, 4);
    if (!pixels) {
        outError = "stb_image failed to load texture: " + colorPath;
        return false;
    }

    const int pixelCount = w * h;
    if (respectAlpha) {
        if (!alphaPath.empty() && alphaPath != colorPath) {
            int aw = 0, ah = 0, ach = 0;
            if (unsigned char* alphaPixels = stbi_load(alphaPath.c_str(), &aw, &ah, &ach, 4)) {
                if (aw == w && ah == h) {
                    for (int i = 0; i < pixelCount; ++i) {
                        const uint8_t aVal = (ach == 4) ? alphaPixels[i * 4 + 3] : alphaPixels[i * 4 + 0];
                        pixels[i * 4 + 3] = aVal;
                    }
                }
                stbi_image_free(alphaPixels);
            }
        }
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
        // Binary cutouts (e.g. fences, signs, graffiti murals) stay in the opaque cutout pass so
        // they write depth cleanly in alpha>=0.5 regions, while genuine semi-transparent surfaces
        // (e.g. glass panels, faint stencils) use the blended transparent pass.
        if (visibleCount > 0) {
            const float translucentFrac = static_cast<float>(translucentCount) / static_cast<float>(visibleCount);
            outHasPartialAlpha = (maxAlpha < 252) || (translucentFrac > 0.35f);
        } else {
            outHasPartialAlpha = true;
        }
    } else {
        // Material has d >= 0.99 and no map_d; ignore unused alpha in PNGs (e.g. referencegrid.png).
        for (int i = 0; i < pixelCount; ++i) {
            pixels[i * 4 + 3] = 255;
        }
    }

    outTex.create();
    glBindTexture(GL_TEXTURE_2D, outTex.id());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    nearestFilter ? GL_NEAREST : GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                    nearestFilter ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);

    stbi_image_free(pixels);
    return true;
}

inline bool uploadSceneMeshGPU(const SceneMeshCPU& cpuMesh,
                               bool nearestFilter,
                               SceneMeshGPU& outGpu,
                               std::string& outError) {
    outGpu = SceneMeshGPU{};
    outGpu.subMeshes = cpuMesh.subMeshes;
    outGpu.globalBounds = cpuMesh.globalBounds;

    outGpu.vao.create();
    outGpu.vbo.create();
    outGpu.ebo.create();

    glBindVertexArray(outGpu.vao.id());

    glBindBuffer(GL_ARRAY_BUFFER, outGpu.vbo.id());
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(cpuMesh.vertices.size() * sizeof(Vertex)),
                 cpuMesh.vertices.data(),
                 GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, outGpu.ebo.id());
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(cpuMesh.indices.size() * sizeof(uint32_t)),
                 cpuMesh.indices.data(),
                 GL_STATIC_DRAW);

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
        bool partialAlpha = false;
        const bool respectAlpha = matDef.hasAlphaMap || (matDef.alpha < 0.99f);
        if (matDef.hasColorMap && !matDef.colorMapPath.empty()) {
            std::string texErr;
            if (!loadTextureRGBA8(matDef.colorMapPath,
                                  matDef.hasAlphaMap ? matDef.alphaMapPath : "",
                                  nearestFilter,
                                  respectAlpha,
                                  matGpu.albedoTex,
                                  partialAlpha,
                                  texErr)) {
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

    // Translucent objects (e.g., train windows) default non-paintable so ink lands behind glass,
    // except the showcase stage GLASS panel which receives ink directly in front of the backdrop.
    for (auto& sm : outGpu.subMeshes) {
        if (sm.materialIndex >= 0 && sm.materialIndex < static_cast<int>(outGpu.materials.size())) {
            if (outGpu.materials[static_cast<size_t>(sm.materialIndex)].usesTransparency && sm.objectName != "GLASS") {
                sm.paintable = false;
            }
        }
    }

    (void)outError;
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

} // namespace renderlib
