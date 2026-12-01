#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include "renderlib/GLHandles.hpp"
#include "renderlib/PaintAtlas.hpp"
#include "renderlib/PBOReadback.hpp"
#include "renderlib/SceneAssets.hpp"
#include "renderlib/ShaderProgram.hpp"

namespace renderlib {

enum class DebugViewMode : int {
    LitDisplay = 0,
    ScoreMask  = 1,
    PaintAtlas = 2,
    DepthBuffer = 3
};

struct InkSplatCmd {
    glm::vec2 screenPos{0.0f};
    float radiusPx = 16.0f;
    bool isWhite = true;
};

struct EnemyInstance {
    int id = 0;
    std::string archetypeId;
    glm::vec2 pos2d{0.0f};
    float zDepth = 0.0f;
    glm::vec3 rotEuler{0.0f};
    float scale = 1.0f;
    float hurtFlash = 0.0f;
    int paintSlot = -1;
    bool active = true;
};

/// 3-pass OpenGL 4.1 Core renderer: Z-prepass -> Batched UV ink splat -> Lit scene + 270x270 score mask.
class SubwayRenderer {
public:
    static constexpr int kMaxSplatsPerFrame = 64;
    static constexpr int kMaxLights = 8;
    static constexpr int kScoreWidth = 270;
    static constexpr int kScoreHeight = 270;

    SubwayRenderer() = default;
    ~SubwayRenderer() = default;

    SubwayRenderer(const SubwayRenderer&) = delete;
    SubwayRenderer& operator=(const SubwayRenderer&) = delete;

    [[nodiscard]] bool init(int width, int height, const std::string& shaderDir, std::string& outError);
    [[nodiscard]] bool resize(int width, int height, std::string& outError);

    /// Loads the persistent subway .obj scene (preserving 'o' groups for visibility/painting).
    [[nodiscard]] bool loadSubwayScene(const std::string& objPath, std::string& outError);

    /// Registers an enemy .obj archetype (normalized to unit-ish scale around origin).
    [[nodiscard]] bool registerEnemyArchetype(const std::string& archetypeId,
                                              const std::string& objPath,
                                              float normalizeScale,
                                              std::string& outError);

    void upsertEnemy(int id,
                     const std::string& archetypeId,
                     const glm::vec2& pos2d,
                     const glm::vec3& rotEuler,
                     float hurtFlash,
                     float scale);
    void removeEnemy(int id);
    void clearEnemies();

    bool setObjectVisible(const std::string& objectName, bool visible);
    bool setObjectPaintable(const std::string& objectName, bool paintable);
    std::vector<std::string> getObjectNames() const;

    /// Sets explicit 3D camera (used for train-car zoom & free-look debug).
    void setCamera(const glm::vec3& pos, const glm::vec3& target, float fovDeg);
    void setOrthoCamera(const glm::vec3& pos, const glm::vec3& target, float orthoHalfHeight);
    void setOrthographic(bool enabled, float explicitHalfHeight = -1.0f);
    bool isOrthographic() const { return m_orthographic; }

    /// Calibrates perspective camera so Z=0 maps 1:1 to [0..width, 0..height] pixel coordinates.
    void setCalibrated2DCamera(float fovDeg = 45.0f, const glm::vec3& worldOffset = glm::vec3(0.0f));

    void setCameraShake(const glm::vec2& offset2d, float rollRad);

    /// Queues an ink splat (screen pixels: x right, y down from top-left) for the next renderFrame().
    void splatInk(const glm::vec2& screenPosTopLeft, float radiusPx, bool isWhite);
    void resetInk();

    /// Projects an initial RGBA8 image onto currently visible paintable surfaces from the active camera.
    [[nodiscard]] bool seedInkFromImage(const uint8_t* rgba, int imgW, int imgH, std::string& outError);

    void setTextureFilterNearest(bool nearest);
    bool isTextureFilterNearest() const { return m_nearestFilter; }

    void setDebugViewMode(DebugViewMode mode) { m_debugViewMode = mode; }
    DebugViewMode debugViewMode() const { return m_debugViewMode; }

    /// Executes Pass 1 (Z-prepass) -> Pass 2 (Batched UV splats) -> Pass 3 (Lit Display).
    void renderFrame(float timeSeconds);

    /// Blits the selected DebugViewMode texture onto the currently bound default framebuffer (0).
    void blitToDefaultFramebuffer(int windowWidth, int windowHeight);

    /// Copies the latest 1080x1080 RGBA8 SceneFBO image via async double-buffered PBOs.
    void readDisplayPixels(std::vector<uint8_t>& outRgba);

    /// Synchronous readback of SceneFBO (useful for single-shot --dump-frame CLI tests).
    void readDisplayPixelsSync(std::vector<uint8_t>& outRgba) const;

    /// Renders 270x270 unlit ownership mask once and tallies White (P1) vs Black (P2) pixels.
    void computeInkCounts(int& outWhitePixels, int& outBlackPixels, std::vector<uint8_t>* outMaskRgba = nullptr);

    int width() const { return m_width; }
    int height() const { return m_height; }
    const AABB& subwayBounds() const { return m_subwayGpu.globalBounds; }
    glm::vec2 worldToScreen2D(const glm::vec3& worldPos) const;
    glm::vec3 screen2DToWorldAtZ(const glm::vec2& screenPosTopLeft, float zPlane = 0.0f) const;

private:
    struct FrameUBOData {
        glm::mat4 view{1.0f};
        glm::mat4 proj{1.0f};
        glm::vec4 eyePosWorld{0.0f, 0.0f, 1.0f, 1.0f};
        glm::vec4 viewport{1080.0f, 1080.0f, 1.0f / 1080.0f, 1.0f / 1080.0f};
        float time = 0.0f;
        float _pad[3] = {0.0f, 0.0f, 0.0f};
    };

    struct PointLightGPU {
        glm::vec4 posRadius{0.0f};
        glm::vec4 colorIntensity{1.0f};
    };

    struct LightUBOData {
        glm::vec4 ambientColor{0.28f, 0.28f, 0.32f, 1.0f};
        int lightCount = 3;
        int _pad[3] = {0, 0, 0};
        PointLightGPU lights[kMaxLights];
    };

    struct SplatBatchUBOData {
        int splatCount = 0;
        int _pad[3] = {0, 0, 0};
        glm::vec4 splats[kMaxSplatsPerFrame];
    };

    [[nodiscard]] bool createRenderTargets(int width, int height, std::string& outError);
    [[nodiscard]] bool loadShaders(const std::string& shaderDir, std::string& outError);
    void createFullscreenQuad();
    void updateFrameUBO(float timeSeconds);
    void setupDefaultLights();
    void computeOrthoHalfExtents(float& outHalfW, float& outHalfH) const;
    void runDepthPrepass();
    void runBatchedSplatPass();
    void runLitPass();
    void drawSubMeshGeometry(const SceneMeshGPU& mesh, const SubMeshDef& sm);
    glm::mat4 computeEnemyModelMatrix(const EnemyInstance& enemy) const;
    bool screenAABBIntersectsAnySplat(const AABB& localBounds, const glm::mat4& modelMat) const;
    int allocateEnemyPaintSlot();

    int m_width = 1080;
    int m_height = 1080;
    bool m_nearestFilter = true;
    DebugViewMode m_debugViewMode = DebugViewMode::LitDisplay;

    glm::vec3 m_camPos{0.0f, 0.0f, 10.0f};
    glm::vec3 m_camTarget{0.0f, 0.0f, 0.0f};
    float m_camFovDeg = 45.0f;
    bool m_orthographic = true;
    float m_orthoHalfHeight = -1.0f;
    glm::vec2 m_shakeOffset2d{0.0f};
    float m_shakeRollRad = 0.0f;
    float m_worldPixelsPerUnit = 1.0f;

    glm::mat4 m_viewMat{1.0f};
    glm::mat4 m_projMat{1.0f};

    // Core GPU objects
    GLBuffer m_frameUbo;
    GLBuffer m_lightUbo;
    GLBuffer m_splatUbo;
    LightUBOData m_lightData{};

    GLFramebuffer m_sceneFbo;
    GLTexture m_sceneColorTex;
    GLTexture m_sceneDepthTex;

    GLFramebuffer m_scoreFbo;
    GLTexture m_scoreColorTex;
    GLRenderbuffer m_scoreDepthRbo;

    GLVertexArray m_quadVao;
    GLBuffer m_quadVbo;

    PaintAtlas m_paintAtlas;
    PBOReadback m_pboReadback;

    // Shaders
    ShaderProgram m_depthShader;
    ShaderProgram m_splatShader;
    ShaderProgram m_litShader;
    ShaderProgram m_scoreShader;
    ShaderProgram m_quadShader;

    // Scene geometry & enemies
    SceneMeshGPU m_subwayGpu;
    std::unordered_map<std::string, SceneMeshGPU> m_enemyArchetypes;
    std::vector<EnemyInstance> m_enemies;
    std::vector<int> m_freeEnemyPaintSlots;
    std::vector<InkSplatCmd> m_pendingSplats;
    int m_nextEnemySlotBase = 0;

    GLTexture m_whiteFallbackTex;
    GLTexture m_seedTex;
    bool m_hasPendingSeed = false;
};

} // namespace renderlib
