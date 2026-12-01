#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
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

} // namespace renderlib
