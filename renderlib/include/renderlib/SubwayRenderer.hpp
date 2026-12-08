#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <GL/glew.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "renderlib/GLHandles.hpp"
#include "renderlib/PaintAtlas.hpp"
#include "renderlib/PBOReadback.hpp"
#include "renderlib/SceneAnimation.hpp"
#include "renderlib/SceneAssets.hpp"
#include "renderlib/SceneLighting.hpp"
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

/// 3-pass OpenGL 4.1 Core renderer: Z-prepass -> Batched UV ink splat -> Lit scene + 270x270 score mask.
class SubwayRenderer {
public:
    static constexpr int kMaxSplatsPerFrame = 64;
    static constexpr int kMaxLights = kMaxSceneLights;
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

    /// Explicitly loads a subway_lights.json lighting + camera metadata file.
    [[nodiscard]] bool loadLightingJson(const std::string& jsonPath, std::string& outError);
    const SceneCameraHint& sceneCameraHint() const { return m_sceneCamHint; }
    const SceneLightUBOData& lightData() const { return m_lightData; }

    /// Loads rigid skeletal bone rig & action clips (optional; unbound meshes stay static).
    [[nodiscard]] bool loadRigJson(const std::string& jsonPath, std::string& outError);
    bool playAnimation(const std::string& clipName, bool loop = false);
    void stopAnimation();
    void resetAnimationPose();
    void advanceAnimation(float deltaSeconds) { m_animator.update(deltaSeconds); }
    bool isAnimationPlaying() const { return m_animator.isPlaying(); }
    float animationDuration(const std::string& clipName) const { return m_animator.clipDuration(clipName); }
    std::vector<std::string> animationClipNames() const { return m_animator.clipNames(); }

    bool setObjectVisible(const std::string& objectName, bool visible);
    bool setObjectPaintable(const std::string& objectName, bool paintable);
    bool setObjectForegroundProp(const std::string& objectName, bool isForegroundProp);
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

    void setInvertSweep(float progress) {
        m_invertSweep = progress < 0.0f ? 0.0f : (progress > 1.0f ? 1.0f : progress);
    }
    float invertSweep() const { return m_invertSweep; }

    /// Executes Pass 1 (Z-prepass) -> Pass 2 (Batched UV splats) -> Pass 3 (Lit Display).
    void renderFrame(float timeSeconds);

    /// Blits the selected DebugViewMode texture onto the currently bound default framebuffer (0).
    void blitToDefaultFramebuffer(int windowWidth, int windowHeight);

    /// Copies the latest 1080x1080 RGBA8 SceneFBO image via async triple-buffered PBOs (top-down).
    void readDisplayPixels(std::vector<uint8_t>& outRgba);

    /// Zero-allocation GPU-flipped readback straight into caller-owned buffer (top-down RGBA8).
    bool readDisplayPixelsDirect(uint8_t* outRgba, size_t byteCount);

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

    struct SplatBatchUBOData {
        int splatCount = 0;
        int _pad[3] = {0, 0, 0};
        glm::vec4 splats[kMaxSplatsPerFrame];
    };

    static_assert(sizeof(FrameUBOData) == 176, "FrameUBOData must match std140");
    static_assert(sizeof(SceneLightUBOData) == 2096, "SceneLightUBOData must match std140");
    static_assert(sizeof(SplatBatchUBOData) == 1040, "SplatBatchUBOData must match std140");

    [[nodiscard]] bool createRenderTargets(int width, int height, std::string& outError);
    [[nodiscard]] bool loadShaders(const std::string& shaderDir, std::string& outError);
    void createFullscreenQuad();
    void updateFrameUBO(float timeSeconds);
    void computeOrthoHalfExtents(float& outHalfW, float& outHalfH) const;
    void runDepthPrepass();
    void runBatchedSplatPass();
    void runLitPass();
    void runOutlinePass();
    void blitSceneFlippedToFlipFbo() const;
    void drawSubMeshGeometry(const SceneMeshGPU& mesh, const SubMeshDef& sm);
    bool screenAABBIntersectsAnySplat(const AABB& localBounds, const glm::mat4& modelMat) const;

    int m_width = 1080;
    int m_height = 1080;
    bool m_nearestFilter = true;
    DebugViewMode m_debugViewMode = DebugViewMode::LitDisplay;
    float m_invertSweep = 0.0f;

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
    SceneLightUBOData m_lightData{};
    SceneCameraHint m_sceneCamHint{};

    GLFramebuffer m_rawSceneFbo;
    GLTexture m_rawSceneColorTex;
    GLTexture m_propMaskTex;

    GLFramebuffer m_sceneFbo;
    GLTexture m_sceneColorTex;
    GLTexture m_sceneDepthTex;

    GLFramebuffer m_flipFbo;
    GLTexture m_flipColorTex;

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
    ShaderProgram m_outlineShader;
    ShaderProgram m_scoreShader;
    ShaderProgram m_quadShader;

    // Scene geometry & rigid skeletal animator
    SceneMeshGPU m_subwayGpu;
    SceneAnimator m_animator;
    float m_lastAnimTime = 0.0f;
    bool m_hasAnimTime = false;
    std::vector<InkSplatCmd> m_pendingSplats;

    GLTexture m_whiteFallbackTex;
    GLTexture m_seedTex;
    bool m_hasPendingSeed = false;
};

namespace detail {

inline constexpr GLuint kFrameUboBinding = 0;
inline constexpr GLuint kLightUboBinding = 1;
inline constexpr GLuint kSplatUboBinding = 2;

inline void setMat4(ShaderProgram& prog, const char* name, const glm::mat4& m) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniformMatrix4fv(loc, 1, GL_FALSE, glm::value_ptr(m));
    }
}

inline void setVec2(ShaderProgram& prog, const char* name, const glm::vec2& v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform2fv(loc, 1, glm::value_ptr(v));
    }
}

inline void setVec3(ShaderProgram& prog, const char* name, const glm::vec3& v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform3fv(loc, 1, glm::value_ptr(v));
    }
}

inline void setVec4(ShaderProgram& prog, const char* name, const glm::vec4& v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform4fv(loc, 1, glm::value_ptr(v));
    }
}

inline void setFloat(ShaderProgram& prog, const char* name, float v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform1f(loc, v);
    }
}

inline void setInt(ShaderProgram& prog, const char* name, int v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform1i(loc, v);
    }
}

inline void flipRowsRGBA8(const uint8_t* src, uint8_t* dst, int w, int h) {
    const size_t rowBytes = static_cast<size_t>(w) * 4;
    for (int y = 0; y < h; ++y) {
        const uint8_t* srcRow = src + static_cast<size_t>(h - 1 - y) * rowBytes;
        uint8_t* dstRow = dst + static_cast<size_t>(y) * rowBytes;
        std::memcpy(dstRow, srcRow, rowBytes);
    }
}

} // namespace detail

inline bool SubwayRenderer::init(int width, int height, const std::string& shaderDir, std::string& outError) {
    if (width <= 0 || height <= 0) {
        outError = "SubwayRenderer::init invalid dimensions";
        return false;
    }

    m_width = width;
    m_height = height;

    if (!loadShaders(shaderDir, outError)) {
        return false;
    }

    m_frameUbo.create();
    glBindBuffer(GL_UNIFORM_BUFFER, m_frameUbo.id());
    glBufferData(GL_UNIFORM_BUFFER, sizeof(FrameUBOData), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, detail::kFrameUboBinding, m_frameUbo.id());

    m_lightUbo.create();
    glBindBuffer(GL_UNIFORM_BUFFER, m_lightUbo.id());
    glBufferData(GL_UNIFORM_BUFFER, sizeof(SceneLightUBOData), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, detail::kLightUboBinding, m_lightUbo.id());

    m_splatUbo.create();
    glBindBuffer(GL_UNIFORM_BUFFER, m_splatUbo.id());
    glBufferData(GL_UNIFORM_BUFFER, sizeof(SplatBatchUBOData), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, detail::kSplatUboBinding, m_splatUbo.id());

    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    createFullscreenQuad();
    m_whiteFallbackTex = createSolidTextureRGBA8(255, 255, 255, 255);
    m_seedTex = createSolidTextureRGBA8(0, 0, 0, 0);

    // 7x7 = 49 slots of 256x256 px (covers the 40 paintable subway objects).
    if (!m_paintAtlas.init(49, 256, outError)) {
        return false;
    }
    if (!createRenderTargets(width, height, outError)) {
        return false;
    }
    if (!m_pboReadback.init(width, height)) {
        outError = "Failed to initialize PBO readback";
        return false;
    }

    setupFallbackSubwayLighting(m_lightData);
    uploadSceneLightingUBO(m_lightUbo.id(), m_lightData);
    setCamera(glm::vec3(7.36f, 5.63f, 5.25f), glm::vec3(-8.5f, 5.63f, 5.25f), 61.045f);
    return true;
}

inline bool SubwayRenderer::resize(int width, int height, std::string& outError) {
    if (width <= 0 || height <= 0) {
        outError = "SubwayRenderer::resize invalid dimensions";
        return false;
    }
    if (width == m_width && height == m_height) {
        return true;
    }
    m_width = width;
    m_height = height;
    if (!createRenderTargets(width, height, outError)) {
        return false;
    }
    if (!m_pboReadback.init(width, height)) {
        outError = "Failed to resize PBO readback";
        return false;
    }
    return true;
}

inline bool SubwayRenderer::loadShaders(const std::string& shaderDir, std::string& outError) {
    const std::filesystem::path dir(shaderDir);

    if (!m_depthShader.loadFromFiles((dir / "depth_prepass.vert").string(),
                                     (dir / "depth_prepass.frag").string(),
                                     outError)) {
        return false;
    }
    m_depthShader.bindUniformBlock("FrameUBO", detail::kFrameUboBinding);
    m_depthShader.use();
    detail::setInt(m_depthShader, "uAlbedoTex", 0);

    if (!m_splatShader.loadFromFiles((dir / "uv_splat.vert").string(),
                                     (dir / "uv_splat.frag").string(),
                                     outError)) {
        return false;
    }
    m_splatShader.bindUniformBlock("FrameUBO", detail::kFrameUboBinding);
    m_splatShader.bindUniformBlock("SplatBatchUBO", detail::kSplatUboBinding);
    m_splatShader.use();
    detail::setInt(m_splatShader, "uSceneDepthTex", 2);
    detail::setInt(m_splatShader, "uSeedTex", 3);

    if (!m_litShader.loadFromFiles((dir / "subway_lit.vert").string(),
                                   (dir / "subway_lit.frag").string(),
                                   outError)) {
        return false;
    }
    m_litShader.bindUniformBlock("FrameUBO", detail::kFrameUboBinding);
    m_litShader.bindUniformBlock("LightUBO", detail::kLightUboBinding);
    m_litShader.use();
    detail::setInt(m_litShader, "uAlbedoTex", 0);
    detail::setInt(m_litShader, "uPaintAtlas", 1);

    if (!m_outlineShader.loadFromFiles((dir / "debug_quad.vert").string(),
                                       (dir / "prop_outline.frag").string(),
                                       outError)) {
        return false;
    }
    m_outlineShader.use();
    detail::setInt(m_outlineShader, "uSceneColorTex", 0);
    detail::setInt(m_outlineShader, "uPropMaskTex", 1);

    if (!m_scoreShader.loadFromFiles((dir / "score_mask.vert").string(),
                                     (dir / "score_mask.frag").string(),
                                     outError)) {
        return false;
    }
    m_scoreShader.bindUniformBlock("FrameUBO", detail::kFrameUboBinding);
    m_scoreShader.use();
    detail::setInt(m_scoreShader, "uAlbedoTex", 0);
    detail::setInt(m_scoreShader, "uPaintAtlas", 1);

    if (!m_quadShader.loadFromFiles((dir / "debug_quad.vert").string(),
                                    (dir / "debug_quad.frag").string(),
                                    outError)) {
        return false;
    }
    m_quadShader.use();
    detail::setInt(m_quadShader, "uSourceTex", 0);

    ShaderProgram::unuse();
    return true;
}

inline bool SubwayRenderer::createRenderTargets(int width, int height, std::string& outError) {
    // Intermediate lit color + foreground prop mask + depth FBO
    m_rawSceneColorTex.create();
    glBindTexture(GL_TEXTURE_2D, m_rawSceneColorTex.id());
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    m_propMaskTex.create();
    glBindTexture(GL_TEXTURE_2D, m_propMaskTex.id());
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    m_sceneDepthTex.create();
    glBindTexture(GL_TEXTURE_2D, m_sceneDepthTex.id());
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_rawSceneFbo.create();
    glBindFramebuffer(GL_FRAMEBUFFER, m_rawSceneFbo.id());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_rawSceneColorTex.id(), 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_propMaskTex.id(), 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_sceneDepthTex.id(), 0);
    GLenum rawDrawBufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, rawDrawBufs);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        outError = "RawSceneFBO incomplete";
        return false;
    }

    // Final post-outline scene color FBO
    m_sceneColorTex.create();
    glBindTexture(GL_TEXTURE_2D, m_sceneColorTex.id());
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_sceneFbo.create();
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo.id());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_sceneColorTex.id(), 0);
    GLenum drawBuf = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &drawBuf);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        outError = "SceneFBO incomplete";
        return false;
    }

    // 270x270 ScoreMask FBO
    m_scoreColorTex.create();
    glBindTexture(GL_TEXTURE_2D, m_scoreColorTex.id());
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kScoreWidth, kScoreHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_scoreDepthRbo.create();
    glBindRenderbuffer(GL_RENDERBUFFER, m_scoreDepthRbo.id());
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kScoreWidth, kScoreHeight);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    m_scoreFbo.create();
    glBindFramebuffer(GL_FRAMEBUFFER, m_scoreFbo.id());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_scoreColorTex.id(), 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_scoreDepthRbo.id());
    glDrawBuffers(1, &drawBuf);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        outError = "ScoreFBO incomplete";
        return false;
    }

    // Top-down hardware-flipped FBO for zero-CPU-flip PBO readbacks.
    m_flipColorTex.create();
    glBindTexture(GL_TEXTURE_2D, m_flipColorTex.id());
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_flipFbo.create();
    glBindFramebuffer(GL_FRAMEBUFFER, m_flipFbo.id());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_flipColorTex.id(), 0);
    glDrawBuffers(1, &drawBuf);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        outError = "FlipFBO incomplete";
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

inline void SubwayRenderer::createFullscreenQuad() {
    static constexpr float kQuadVerts[] = {
        // pos      // uv
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
    };

    m_quadVao.create();
    m_quadVbo.create();

    glBindVertexArray(m_quadVao.id());
    glBindBuffer(GL_ARRAY_BUFFER, m_quadVbo.id());
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadVerts), kQuadVerts, GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));

    glBindVertexArray(0);
}

inline bool SubwayRenderer::loadLightingJson(const std::string& jsonPath, std::string& outError) {
    SceneCameraHint hint{};
    if (!loadSceneLightingFromJson(jsonPath, m_lightData, &hint, outError)) {
        return false;
    }
    if (hint.valid) {
        m_sceneCamHint = hint;
    }
    uploadSceneLightingUBO(m_lightUbo.id(), m_lightData);
    return true;
}

inline bool SubwayRenderer::loadRigJson(const std::string& jsonPath, std::string& outError) {
    if (!m_animator.loadFromJson(jsonPath, outError)) {
        return false;
    }
    m_animator.bindSubMeshes(m_subwayGpu.subMeshes);
    return true;
}

inline bool SubwayRenderer::playAnimation(const std::string& clipName, bool loop) {
    return m_animator.play(clipName, loop);
}

inline void SubwayRenderer::stopAnimation() {
    m_animator.stop();
}

inline void SubwayRenderer::resetAnimationPose() {
    m_animator.resetPose();
}

inline bool SubwayRenderer::loadSubwayScene(const std::string& objPath, std::string& outError) {
    SceneMeshCPU cpu;
    if (!parseObjWithObjects(objPath, cpu, outError)) {
        return false;
    }

    int maxObjectSlot = -1;
    for (const auto& sm : cpu.subMeshes) {
        maxObjectSlot = std::max(maxObjectSlot, sm.paintSlot);
    }
    const int neededSlots = std::max(49, maxObjectSlot + 1);
    if (neededSlots > m_paintAtlas.totalSlots()) {
        if (!m_paintAtlas.init(neededSlots, 256, outError)) {
            return false;
        }
    }

    if (!uploadSceneMeshGPU(cpu, m_nearestFilter, m_subwayGpu, outError)) {
        return false;
    }

    m_paintAtlas.clearAll();
    m_sceneCamHint = SceneCameraHint{};
    const std::string lightsJson = findDefaultLightingJsonForObj(objPath);
    std::string lightErr;
    if (lightsJson.empty() || !loadLightingJson(lightsJson, lightErr)) {
        setupFallbackSubwayLighting(m_lightData);
        uploadSceneLightingUBO(m_lightUbo.id(), m_lightData);
    }

    const std::string rigJson = SceneAnimator::findDefaultRigJsonForObj(objPath);
    std::string rigErr;
    if (rigJson.empty() || !loadRigJson(rigJson, rigErr)) {
        m_animator.clear();
        m_animator.bindSubMeshes(m_subwayGpu.subMeshes);
    }
    m_hasAnimTime = false;
    return true;
}

inline bool SubwayRenderer::setObjectVisible(const std::string& objectName, bool visible) {
    bool found = false;
    for (auto& sm : m_subwayGpu.subMeshes) {
        if (sm.objectName == objectName) {
            sm.visible = visible;
            found = true;
        }
    }
    return found;
}

inline bool SubwayRenderer::setObjectPaintable(const std::string& objectName, bool paintable) {
    bool found = false;
    for (auto& sm : m_subwayGpu.subMeshes) {
        if (sm.objectName == objectName) {
            sm.paintable = paintable;
            found = true;
        }
    }
    return found;
}

inline bool SubwayRenderer::setObjectForegroundProp(const std::string& objectName, bool isForegroundProp) {
    bool found = false;
    for (auto& sm : m_subwayGpu.subMeshes) {
        if (sm.objectName == objectName) {
            sm.foregroundProp = isForegroundProp;
            found = true;
        }
    }
    return found;
}

inline std::vector<std::string> SubwayRenderer::getObjectNames() const {
    std::vector<std::string> names;
    for (const auto& sm : m_subwayGpu.subMeshes) {
        if (std::find(names.begin(), names.end(), sm.objectName) == names.end()) {
            names.push_back(sm.objectName);
        }
    }
    return names;
}

inline void SubwayRenderer::setCamera(const glm::vec3& pos, const glm::vec3& target, float fovDeg) {
    m_camPos = pos;
    m_camTarget = target;
    m_camFovDeg = std::clamp(fovDeg, 15.0f, 120.0f);
}

inline void SubwayRenderer::setOrthoCamera(const glm::vec3& pos, const glm::vec3& target, float orthoHalfHeight) {
    m_camPos = pos;
    m_camTarget = target;
    m_orthographic = true;
    m_orthoHalfHeight = (orthoHalfHeight > 0.0f) ? orthoHalfHeight : -1.0f;
}

inline void SubwayRenderer::setOrthographic(bool enabled, float explicitHalfHeight) {
    m_orthographic = enabled;
    m_orthoHalfHeight = (explicitHalfHeight > 0.0f) ? explicitHalfHeight : -1.0f;
}

inline void SubwayRenderer::computeOrthoHalfExtents(float& outHalfW, float& outHalfH) const {
    const float aspect = static_cast<float>(m_width) / static_cast<float>(std::max(1, m_height));
    if (m_orthoHalfHeight > 0.0f) {
        outHalfH = m_orthoHalfHeight;
    } else {
        const float refDist = std::max(0.5f, glm::length(m_camTarget - m_camPos));
        outHalfH = refDist * std::tan(glm::radians(m_camFovDeg) * 0.5f);
    }
    outHalfW = outHalfH * aspect;
}

inline void SubwayRenderer::setCalibrated2DCamera(float fovDeg, const glm::vec3& worldOffset) {
    m_camFovDeg = fovDeg;
    m_camPos = glm::vec3(5.2f, 0.10f, 0.06f) + worldOffset;
    m_camTarget = glm::vec3(-8.5f, 0.10f, 0.06f) + worldOffset;
}

inline void SubwayRenderer::setCameraShake(const glm::vec2& offset2d, float rollRad) {
    m_shakeOffset2d = offset2d;
    m_shakeRollRad = rollRad;
}

inline void SubwayRenderer::splatInk(const glm::vec2& screenPosTopLeft, float radiusPx, bool isWhite) {
    if (m_pendingSplats.size() >= static_cast<size_t>(kMaxSplatsPerFrame)) {
        return;
    }
    m_pendingSplats.push_back(InkSplatCmd{screenPosTopLeft, std::max(1.0f, radiusPx), isWhite});
}

inline void SubwayRenderer::resetInk() {
    m_paintAtlas.clearAll();
    m_pendingSplats.clear();
    m_hasPendingSeed = false;
}

inline bool SubwayRenderer::seedInkFromImage(const uint8_t* rgba, int imgW, int imgH, std::string& outError) {
    if (!rgba || imgW <= 0 || imgH <= 0) {
        outError = "seedInkFromImage invalid buffer";
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, m_seedTex.id());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, imgW, imgH, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    m_hasPendingSeed = true;
    return true;
}

inline void SubwayRenderer::setTextureFilterNearest(bool nearest) {
    m_nearestFilter = nearest;
    setMaterialsTextureFilter(m_subwayGpu, nearest);
}

inline void SubwayRenderer::updateFrameUBO(float timeSeconds) {
    const glm::vec3 forward = glm::normalize(m_camTarget - m_camPos);
    const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
    const glm::vec3 right = glm::normalize(glm::cross(forward, worldUp));
    const glm::vec3 camUp = glm::cross(right, forward);

    const glm::vec3 rotatedUp =
        camUp * std::cos(m_shakeRollRad) + right * std::sin(m_shakeRollRad);

    // Convert 2D screen-pixel shake into tiny world-space shift at plane distance.
    const float refDist = std::max(0.5f, glm::length(m_camTarget - m_camPos));
    const float aspect = static_cast<float>(m_width) / static_cast<float>(std::max(1, m_height));
    float orthoHalfW = 0.0f;
    float orthoHalfH = 0.0f;
    computeOrthoHalfExtents(orthoHalfW, orthoHalfH);
    const float visibleHalfH = m_orthographic
        ? orthoHalfH
        : (refDist * std::tan(glm::radians(m_camFovDeg) * 0.5f));
    const float worldUnitsPerPx = (2.0f * visibleHalfH) /
                                  static_cast<float>(std::max(1, m_height));
    const glm::vec3 shakeShift =
        right * (m_shakeOffset2d.x * worldUnitsPerPx) -
        rotatedUp * (m_shakeOffset2d.y * worldUnitsPerPx);

    const glm::vec3 eye = m_camPos + shakeShift;
    const glm::vec3 tgt = m_camTarget + shakeShift;

    m_viewMat = glm::lookAt(eye, tgt, rotatedUp);
    if (m_orthographic) {
        constexpr float kOrthoNear = 0.05f;
        constexpr float kOrthoFar = 80.0f;
        m_projMat = glm::ortho(-orthoHalfW, orthoHalfW, -orthoHalfH, orthoHalfH, kOrthoNear, kOrthoFar);
    } else {
        m_projMat = glm::perspective(glm::radians(m_camFovDeg), aspect, 0.1f, 120.0f);
    }

    FrameUBOData frameData;
    frameData.view = m_viewMat;
    frameData.proj = m_projMat;
    frameData.eyePosWorld = glm::vec4(eye, 1.0f);
    frameData.viewport = glm::vec4(
        static_cast<float>(m_width),
        static_cast<float>(m_height),
        1.0f / static_cast<float>(m_width),
        1.0f / static_cast<float>(m_height));
    frameData.time = timeSeconds;

    glBindBuffer(GL_UNIFORM_BUFFER, m_frameUbo.id());
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(FrameUBOData), &frameData);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

inline glm::vec3 SubwayRenderer::screen2DToWorldAtZ(const glm::vec2& screenPosTopLeft, float zPlaneDist) const {
    const float dist = (zPlaneDist > 0.1f) ? zPlaneDist : 11.0f;
    const glm::vec3 forward = glm::normalize(m_camTarget - m_camPos);
    const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 up = glm::cross(right, forward);

    const float aspect = static_cast<float>(m_width) / static_cast<float>(std::max(1, m_height));
    float halfH = dist * std::tan(glm::radians(m_camFovDeg) * 0.5f);
    float halfW = halfH * aspect;
    if (m_orthographic) {
        computeOrthoHalfExtents(halfW, halfH);
    }

    const float ndcX = (screenPosTopLeft.x / static_cast<float>(m_width)) * 2.0f - 1.0f;
    const float ndcY = 1.0f - (screenPosTopLeft.y / static_cast<float>(m_height)) * 2.0f;

    return m_camPos + forward * dist + right * (ndcX * halfW) + up * (ndcY * halfH);
}

inline glm::vec2 SubwayRenderer::worldToScreen2D(const glm::vec3& worldPos) const {
    glm::vec4 clip = m_projMat * m_viewMat * glm::vec4(worldPos, 1.0f);
    if (clip.w <= 1e-5f) {
        return glm::vec2(-1.0f);
    }
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    return glm::vec2(
        (ndc.x * 0.5f + 0.5f) * static_cast<float>(m_width),
        (1.0f - (ndc.y * 0.5f + 0.5f)) * static_cast<float>(m_height));
}

inline bool SubwayRenderer::screenAABBIntersectsAnySplat(const AABB& localBounds, const glm::mat4& modelMat) const {
    if (m_hasPendingSeed) {
        return true;
    }
    if (m_pendingSplats.empty()) {
        return false;
    }

    const glm::vec3 corners[8] = {
        {localBounds.min.x, localBounds.min.y, localBounds.min.z},
        {localBounds.max.x, localBounds.min.y, localBounds.min.z},
        {localBounds.min.x, localBounds.max.y, localBounds.min.z},
        {localBounds.max.x, localBounds.max.y, localBounds.min.z},
        {localBounds.min.x, localBounds.min.y, localBounds.max.z},
        {localBounds.max.x, localBounds.min.y, localBounds.max.z},
        {localBounds.min.x, localBounds.max.y, localBounds.max.z},
        {localBounds.max.x, localBounds.max.y, localBounds.max.z},
    };

    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float maxY = std::numeric_limits<float>::lowest();
    bool anyInFront = false;

    const glm::mat4 mvp = m_projMat * m_viewMat * modelMat;
    for (const auto& c : corners) {
        const glm::vec4 clip = mvp * glm::vec4(c, 1.0f);
        if (clip.w <= 0.05f) {
            // Corner crosses near plane -> conservatively treat as intersecting screen.
            return true;
        }
        anyInFront = true;
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        const float px = (ndc.x * 0.5f + 0.5f) * static_cast<float>(m_width);
        const float py = (1.0f - (ndc.y * 0.5f + 0.5f)) * static_cast<float>(m_height);
        minX = std::min(minX, px);
        maxX = std::max(maxX, px);
        minY = std::min(minY, py);
        maxY = std::max(maxY, py);
    }

    if (!anyInFront) {
        return false;
    }

    for (const auto& s : m_pendingSplats) {
        const float cx = std::clamp(s.screenPos.x, minX, maxX);
        const float cy = std::clamp(s.screenPos.y, minY, maxY);
        const float dx = s.screenPos.x - cx;
        const float dy = s.screenPos.y - cy;
        if (dx * dx + dy * dy <= s.radiusPx * s.radiusPx) {
            return true;
        }
    }
    return false;
}

inline void SubwayRenderer::drawSubMeshGeometry(const SceneMeshGPU& mesh, const SubMeshDef& sm) {
    (void)mesh;
    glDrawElements(GL_TRIANGLES,
                   static_cast<GLsizei>(sm.indexCount),
                   GL_UNSIGNED_INT,
                   reinterpret_cast<const void*>(static_cast<uintptr_t>(sm.indexOffset) * sizeof(uint32_t)));
}

inline void SubwayRenderer::runDepthPrepass() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_rawSceneFbo.id());
    glViewport(0, 0, m_width, m_height);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    glClear(GL_DEPTH_BUFFER_BIT);

    m_depthShader.use();

    if (m_subwayGpu.vao.valid()) {
        glBindVertexArray(m_subwayGpu.vao.id());
        for (size_t i = 0; i < m_subwayGpu.subMeshes.size(); ++i) {
            const auto& sm = m_subwayGpu.subMeshes[i];
            if (!sm.visible) {
                continue;
            }
            const auto& mat = m_subwayGpu.materials[static_cast<size_t>(sm.materialIndex)];
            if (mat.usesTransparency) {
                continue; // Do not let glass block depth prepass for walls/seats behind it.
            }
            detail::setMat4(m_depthShader, "uModel", m_animator.subMeshModelMatrix(i));
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            detail::setVec2(m_depthShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            detail::setFloat(m_depthShader, "uMaterialAlpha", mat.def.alpha);
            drawSubMeshGeometry(m_subwayGpu, sm);
        }
    }

    glBindVertexArray(0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

inline void SubwayRenderer::runBatchedSplatPass() {
    if (m_pendingSplats.empty() && !m_hasPendingSeed) {
        return;
    }

    SplatBatchUBOData batch{};
    batch.splatCount = static_cast<int>(std::min(m_pendingSplats.size(), static_cast<size_t>(kMaxSplatsPerFrame)));
    for (int i = 0; i < batch.splatCount; ++i) {
        const auto& s = m_pendingSplats[static_cast<size_t>(i)];
        batch.splats[i] = glm::vec4(s.screenPos.x, s.screenPos.y, s.radiusPx, s.isWhite ? 1.0f : -1.0f);
    }

    glBindBuffer(GL_UNIFORM_BUFFER, m_splatUbo.id());
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(SplatBatchUBOData), &batch);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, m_paintAtlas.fboId());
    const int atlasRes = m_paintAtlas.atlasResolution();
    glViewport(0, 0, atlasRes, atlasRes);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    m_splatShader.use();
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_sceneDepthTex.id());
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, m_seedTex.id());
    detail::setInt(m_splatShader, "uUseSeedTex", m_hasPendingSeed ? 1 : 0);

    if (m_subwayGpu.vao.valid()) {
        glBindVertexArray(m_subwayGpu.vao.id());
        for (size_t i = 0; i < m_subwayGpu.subMeshes.size(); ++i) {
            const auto& sm = m_subwayGpu.subMeshes[i];
            if (!sm.visible || !sm.paintable || sm.paintSlot < 0) {
                continue;
            }
            const glm::mat4 modelMat = m_animator.subMeshModelMatrix(i);
            if (!screenAABBIntersectsAnySplat(sm.localBounds, modelMat)) {
                continue;
            }
            detail::setMat4(m_splatShader, "uModel", modelMat);
            detail::setVec4(m_splatShader, "uAtlasRect", m_paintAtlas.tileRect(sm.paintSlot));
            drawSubMeshGeometry(m_subwayGpu, sm);
        }
    }

    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_pendingSplats.clear();
    m_hasPendingSeed = false;
}

inline void SubwayRenderer::runLitPass() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_rawSceneFbo.id());
    glViewport(0, 0, m_width, m_height);

    const GLenum drawBufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, drawBufs);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    static constexpr float kClearScene[4] = {0.06f, 0.07f, 0.10f, 1.0f};
    static constexpr float kClearMask[4]  = {0.0f, 0.0f, 0.0f, 0.0f};
    glClearBufferfv(GL_COLOR, 0, kClearScene);
    glClearBufferfv(GL_COLOR, 1, kClearMask);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    m_litShader.use();
    detail::setFloat(m_litShader, "uInvertSweep", m_invertSweep);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_paintAtlas.textureId());

    auto drawMeshPass = [&](const SceneMeshGPU& mesh,
                            bool transparentPass) {
        if (!mesh.vao.valid()) {
            return;
        }
        glBindVertexArray(mesh.vao.id());
        detail::setInt(m_litShader, "uOpaquePass", transparentPass ? 0 : 1);

        for (size_t i = 0; i < mesh.subMeshes.size(); ++i) {
            const auto& sm = mesh.subMeshes[i];
            if (!sm.visible) {
                continue;
            }
            const auto& mat = mesh.materials[static_cast<size_t>(sm.materialIndex)];
            if (mat.usesTransparency != transparentPass) {
                continue;
            }

            const glm::mat4 modelMat = m_animator.subMeshModelMatrix(i);
            const glm::mat4 normalMat = glm::transpose(glm::inverse(modelMat));
            detail::setMat4(m_litShader, "uModel", modelMat);
            detail::setMat4(m_litShader, "uNormalMat", normalMat);

            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            detail::setVec2(m_litShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            detail::setVec3(m_litShader, "uBaseDiffuse", mat.def.diffuse);
            detail::setVec3(m_litShader, "uSpecularColor", mat.def.specular);
            detail::setFloat(m_litShader, "uShininess", mat.def.shininess);
            detail::setFloat(m_litShader, "uMaterialAlpha", mat.def.alpha);

            const bool canPaint = sm.paintable && sm.paintSlot >= 0 && !sm.foregroundProp;
            detail::setInt(m_litShader, "uPaintable", canPaint ? 1 : 0);
            detail::setInt(m_litShader, "uForegroundProp", sm.foregroundProp ? 1 : 0);
            detail::setInt(m_litShader, "uPropId", std::max(0, sm.paintSlot));
            if (canPaint) {
                detail::setVec4(m_litShader, "uAtlasRect", m_paintAtlas.tileRect(sm.paintSlot));
            }

            drawSubMeshGeometry(mesh, sm);
        }
    };

    // Opaque pass (zero overdraw against Z-prepass)
    drawMeshPass(m_subwayGpu, false);

    // Translucent pass (preserve prop outline mask from opaque foreground props)
    glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    drawMeshPass(m_subwayGpu, true);

    glDisable(GL_BLEND);
    glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

inline void SubwayRenderer::runOutlinePass() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo.id());
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    m_outlineShader.use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_rawSceneColorTex.id());
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_propMaskTex.id());

    glBindVertexArray(m_quadVao.id());
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    ShaderProgram::unuse();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

inline void SubwayRenderer::renderFrame(float timeSeconds) {
    if (m_hasAnimTime) {
        const float dt = std::clamp(timeSeconds - m_lastAnimTime, 0.0f, 0.25f);
        m_animator.update(dt);
    }
    m_lastAnimTime = timeSeconds;
    m_hasAnimTime = true;
    updateFrameUBO(timeSeconds);
    runDepthPrepass();
    runBatchedSplatPass();
    runLitPass();
    runOutlinePass();
}

inline void SubwayRenderer::computeInkCounts(int& outWhitePixels,
                                             int& outBlackPixels,
                                             std::vector<uint8_t>* outMaskRgba) {
    outWhitePixels = 0;
    outBlackPixels = 0;

    glBindFramebuffer(GL_FRAMEBUFFER, m_scoreFbo.id());
    glViewport(0, 0, kScoreWidth, kScoreHeight);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    glClearColor(0.5f, 0.5f, 0.5f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    m_scoreShader.use();
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_paintAtlas.textureId());

    auto drawScoreMesh = [&](const SceneMeshGPU& mesh, bool transparentPass) {
        if (!mesh.vao.valid()) {
            return;
        }
        glBindVertexArray(mesh.vao.id());
        for (size_t i = 0; i < mesh.subMeshes.size(); ++i) {
            const auto& sm = mesh.subMeshes[i];
            if (!sm.visible) {
                continue;
            }
            const auto& mat = mesh.materials[static_cast<size_t>(sm.materialIndex)];
            if (mat.usesTransparency != transparentPass) {
                continue;
            }
            if (transparentPass && (!sm.paintable || sm.paintSlot < 0)) {
                continue;
            }
            detail::setMat4(m_scoreShader, "uModel", m_animator.subMeshModelMatrix(i));
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            detail::setVec2(m_scoreShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            detail::setFloat(m_scoreShader, "uMaterialAlpha", mat.def.alpha);

            const bool canPaint = sm.paintable && sm.paintSlot >= 0;
            detail::setInt(m_scoreShader, "uPaintable", canPaint ? 1 : 0);
            if (canPaint) {
                detail::setVec4(m_scoreShader, "uAtlasRect", m_paintAtlas.tileRect(sm.paintSlot));
            }
            drawSubMeshGeometry(mesh, sm);
        }
    };

    drawScoreMesh(m_subwayGpu, false);
    drawScoreMesh(m_subwayGpu, true);

    glBindVertexArray(0);

    std::vector<uint8_t> raw(static_cast<size_t>(kScoreWidth) * kScoreHeight * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, kScoreWidth, kScoreHeight, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    const int count = kScoreWidth * kScoreHeight;
    for (int i = 0; i < count; ++i) {
        const uint8_t r = raw[static_cast<size_t>(i) * 4 + 0];
        if (r > 200) {
            ++outWhitePixels;
        } else if (r < 55) {
            ++outBlackPixels;
        }
    }

    if (outMaskRgba) {
        outMaskRgba->resize(raw.size());
        detail::flipRowsRGBA8(raw.data(), outMaskRgba->data(), kScoreWidth, kScoreHeight);
    }
}

inline void SubwayRenderer::blitToDefaultFramebuffer(int windowWidth, int windowHeight) {
    GLuint sourceTex = m_sceneColorTex.id();
    int isDepth = 0;
    if (m_debugViewMode == DebugViewMode::ScoreMask) {
        int w = 0, b = 0;
        computeInkCounts(w, b, nullptr);
        sourceTex = m_scoreColorTex.id();
    } else if (m_debugViewMode == DebugViewMode::PaintAtlas) {
        sourceTex = m_paintAtlas.textureId();
    } else if (m_debugViewMode == DebugViewMode::DepthBuffer) {
        sourceTex = m_sceneDepthTex.id();
        isDepth = 1;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, windowWidth, windowHeight);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    m_quadShader.use();
    detail::setInt(m_quadShader, "uIsDepth", isDepth);
    detail::setInt(m_quadShader, "uIsOrtho", m_orthographic ? 1 : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sourceTex);

    glBindVertexArray(m_quadVao.id());
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    ShaderProgram::unuse();
}

inline void SubwayRenderer::blitSceneFlippedToFlipFbo() const {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_sceneFbo.id());
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_flipFbo.id());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glDisable(GL_SCISSOR_TEST);
    glBlitFramebuffer(0, m_height, m_width, 0, 0, 0, m_width, m_height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
}

inline bool SubwayRenderer::readDisplayPixelsDirect(uint8_t* outRgba, size_t byteCount) {
    blitSceneFlippedToFlipFbo();
    return m_pboReadback.captureAndCopyDirect(m_flipFbo.id(), outRgba, byteCount);
}

inline void SubwayRenderer::readDisplayPixels(std::vector<uint8_t>& outRgba) {
    blitSceneFlippedToFlipFbo();
    m_pboReadback.captureAndCopy(m_flipFbo.id(), outRgba);
}

inline void SubwayRenderer::readDisplayPixelsSync(std::vector<uint8_t>& outRgba) const {
    const size_t byteCount = static_cast<size_t>(m_width) * m_height * 4;
    std::vector<uint8_t> bottomUp(byteCount);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_sceneFbo.id());
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, bottomUp.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);

    outRgba.resize(byteCount);
    detail::flipRowsRGBA8(bottomUp.data(), outRgba.data(), m_width, m_height);
}

} // namespace renderlib
