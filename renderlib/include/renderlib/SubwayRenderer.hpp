#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "renderlib/GLHandles.hpp"
#include "renderlib/PaintAtlas.hpp"
#include "renderlib/SceneAssets.hpp"
#include "renderlib/ShaderProgram.hpp"

namespace renderlib {

/// View modes available via debug_quad (useful for visualizing each pass in class).
enum class DebugViewMode : int {
    LitDisplay = 0,
    PaintAtlas = 1,
    DepthBuffer = 2
};

/// One queued circular ink stamp in top-left window pixel coordinates.
struct InkSplatCmd {
    glm::vec2 screenPos{0.0f};
    float radiusPx = 16.0f;
    bool isTeamA = true;
};

/// Simplified 3-pass OpenGL 4.1 Core renderer:
///   Pass 1: Z-Prepass           (depth-only into m_sceneDepthTex)
///   Pass 2: UV-Space Ink Splat  (stamps circular splats into PaintAtlas tiles, depth-occluded)
///   Pass 3: Basic Blinn-Phong   (single point light + textured albedo + PaintAtlas ink)
class SubwayRenderer {
public:
    static constexpr int kMaxSplatsPerFrame = 64;

    SubwayRenderer() = default;
    ~SubwayRenderer() = default;

    SubwayRenderer(const SubwayRenderer&) = delete;
    SubwayRenderer& operator=(const SubwayRenderer&) = delete;

    [[nodiscard]] bool init(int width, int height, const std::string& shaderDir, std::string& outError);
    [[nodiscard]] bool resize(int width, int height, std::string& outError);

    /// Loads the subway .obj/.mtl scene and assigns each object a PaintAtlas tile slot.
    [[nodiscard]] bool loadSubwayScene(const std::string& objPath, std::string& outError);

    void setCamera(const glm::vec3& pos, const glm::vec3& target, float fovDeg);
    void setLight(const glm::vec3& pos, const glm::vec3& color, const glm::vec3& ambient);

    bool setObjectVisible(const std::string& objectName, bool visible);
    bool setObjectPaintable(const std::string& objectName, bool paintable);
    std::vector<std::string> getObjectNames() const;

    /// Queues an ink splat (screen pixels: x right, y down from top-left) for the next renderFrame().
    void splatInk(const glm::vec2& screenPosTopLeft, float radiusPx, bool isTeamA);
    void resetInk();

    void setTextureFilterNearest(bool nearest);
    bool isTextureFilterNearest() const { return m_nearestFilter; }

    void setDebugViewMode(DebugViewMode mode) { m_debugViewMode = mode; }
    DebugViewMode debugViewMode() const { return m_debugViewMode; }

    /// Runs Pass 1 (Z-Prepass) -> Pass 2 (Batched UV Splat) -> Pass 3 (Single-Light Blinn-Phong).
    void renderFrame(float timeSeconds = 0.0f);

    /// Displays the active DebugViewMode texture on the default framebuffer (window).
    void blitToDefaultFramebuffer(int windowWidth, int windowHeight);

    /// Simple synchronous RGBA8 readback of m_sceneFbo (top-down row order) for screenshots/tests.
    void readColorPixelsTopDown(std::vector<uint8_t>& outRgba) const;

    int width() const { return m_width; }
    int height() const { return m_height; }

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
    static_assert(sizeof(SplatBatchUBOData) == 1040, "SplatBatchUBOData must match std140");

    [[nodiscard]] bool createRenderTargets(int width, int height, std::string& outError);
    [[nodiscard]] bool loadShaders(const std::string& shaderDir, std::string& outError);
    void createFullscreenQuad();
    void updateFrameUBO(float timeSeconds);
    void runDepthPrepass();
    void runBatchedSplatPass();
    void runLitPass();
    void drawSubMeshGeometry(const SubMeshDef& sm) const;

    int m_width = 1080;
    int m_height = 1080;
    bool m_nearestFilter = true;
    DebugViewMode m_debugViewMode = DebugViewMode::LitDisplay;

    // 3D perspective camera parameters
    glm::vec3 m_camPos{7.36f, 5.63f, 5.25f};
    glm::vec3 m_camTarget{-8.5f, 5.63f, 5.25f};
    float m_camFovDeg = 61.045f;

    // Single hardcoded Blinn-Phong point light positioned on the viewer (+X) side of the subway scene
    glm::vec3 m_lightPos{5.5f, 6.5f, 5.25f};
    glm::vec3 m_lightColor{1.45f, 1.38f, 1.28f};
    glm::vec3 m_ambientColor{0.32f, 0.34f, 0.38f};

    // Shared UBOs
    GLBuffer m_frameUbo;
    GLBuffer m_splatUbo;

    // Single offscreen scene framebuffer holding both Color and Depth attachments
    GLFramebuffer m_sceneFbo;
    GLTexture m_sceneColorTex;
    GLTexture m_sceneDepthTex;

    // Fullscreen quad used to present Color / PaintAtlas / Depth onto the window
    GLVertexArray m_quadVao;
    GLBuffer m_quadVbo;

    // Virtual UV tile atlas for persistent painted surfaces
    PaintAtlas m_paintAtlas;

    // The 4 shader programs used by the simplified pipeline
    ShaderProgram m_depthShader;
    ShaderProgram m_splatShader;
    ShaderProgram m_litShader;
    ShaderProgram m_quadShader;

    SceneMeshGPU m_subwayGpu;
    std::vector<InkSplatCmd> m_pendingSplats;
};

namespace detail {

inline constexpr GLuint kFrameUboBinding = 0;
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

    m_splatUbo.create();
    glBindBuffer(GL_UNIFORM_BUFFER, m_splatUbo.id());
    glBufferData(GL_UNIFORM_BUFFER, sizeof(SplatBatchUBOData), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, detail::kSplatUboBinding, m_splatUbo.id());

    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    createFullscreenQuad();

    // 7x7 = 49 slots of 256x256 px (covers paintable subway objects).
    if (!m_paintAtlas.init(49, 256, outError)) {
        return false;
    }
    if (!createRenderTargets(width, height, outError)) {
        return false;
    }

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
    return createRenderTargets(width, height, outError);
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

    if (!m_litShader.loadFromFiles((dir / "subway_lit.vert").string(),
                                   (dir / "subway_lit.frag").string(),
                                   outError)) {
        return false;
    }
    m_litShader.bindUniformBlock("FrameUBO", detail::kFrameUboBinding);
    m_litShader.use();
    detail::setInt(m_litShader, "uAlbedoTex", 0);
    detail::setInt(m_litShader, "uPaintAtlas", 1);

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
    m_sceneColorTex.create();
    glBindTexture(GL_TEXTURE_2D, m_sceneColorTex.id());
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

    m_sceneFbo.create();
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo.id());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_sceneColorTex.id(), 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_sceneDepthTex.id(), 0);
    GLenum drawBuf = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &drawBuf);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        outError = "SceneFBO incomplete";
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
    return true;
}

inline void SubwayRenderer::setCamera(const glm::vec3& pos, const glm::vec3& target, float fovDeg) {
    m_camPos = pos;
    m_camTarget = target;
    m_camFovDeg = std::clamp(fovDeg, 15.0f, 120.0f);
}

inline void SubwayRenderer::setLight(const glm::vec3& pos, const glm::vec3& color, const glm::vec3& ambient) {
    m_lightPos = pos;
    m_lightColor = color;
    m_ambientColor = ambient;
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

inline std::vector<std::string> SubwayRenderer::getObjectNames() const {
    std::vector<std::string> names;
    for (const auto& sm : m_subwayGpu.subMeshes) {
        if (std::find(names.begin(), names.end(), sm.objectName) == names.end()) {
            names.push_back(sm.objectName);
        }
    }
    return names;
}

inline void SubwayRenderer::splatInk(const glm::vec2& screenPosTopLeft, float radiusPx, bool isTeamA) {
    if (m_pendingSplats.size() >= static_cast<size_t>(kMaxSplatsPerFrame)) {
        return;
    }
    m_pendingSplats.push_back(InkSplatCmd{screenPosTopLeft, std::max(1.0f, radiusPx), isTeamA});
}

inline void SubwayRenderer::resetInk() {
    m_paintAtlas.clearAll();
    m_pendingSplats.clear();
}

inline void SubwayRenderer::setTextureFilterNearest(bool nearest) {
    m_nearestFilter = nearest;
    setMaterialsTextureFilter(m_subwayGpu, nearest);
}

inline void SubwayRenderer::updateFrameUBO(float timeSeconds) {
    const float aspect = static_cast<float>(m_width) / static_cast<float>(std::max(1, m_height));
    const glm::mat4 viewMat = glm::lookAt(m_camPos, m_camTarget, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 projMat = glm::perspective(glm::radians(m_camFovDeg), aspect, 0.1f, 120.0f);

    FrameUBOData frameData;
    frameData.view = viewMat;
    frameData.proj = projMat;
    frameData.eyePosWorld = glm::vec4(m_camPos, 1.0f);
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

inline void SubwayRenderer::drawSubMeshGeometry(const SubMeshDef& sm) const {
    glDrawElements(GL_TRIANGLES,
                   static_cast<GLsizei>(sm.indexCount),
                   GL_UNSIGNED_INT,
                   reinterpret_cast<const void*>(static_cast<uintptr_t>(sm.indexOffset) * sizeof(uint32_t)));
}

inline void SubwayRenderer::runDepthPrepass() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo.id());
    glViewport(0, 0, m_width, m_height);

    // Write depth buffer only (no color output) so Pass 2 knows which pixels are closest.
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    glClear(GL_DEPTH_BUFFER_BIT);

    m_depthShader.use();
    detail::setMat4(m_depthShader, "uModel", glm::mat4(1.0f));

    if (m_subwayGpu.vao.valid()) {
        glBindVertexArray(m_subwayGpu.vao.id());
        for (const auto& sm : m_subwayGpu.subMeshes) {
            if (!sm.visible) {
                continue;
            }
            const auto& mat = m_subwayGpu.materials[static_cast<size_t>(sm.materialIndex)];
            if (mat.usesTransparency) {
                continue; // Do not let transparent glass hide walls behind it.
            }
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            detail::setVec2(m_depthShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            detail::setFloat(m_depthShader, "uMaterialAlpha", mat.def.alpha);
            drawSubMeshGeometry(sm);
        }
    }

    glBindVertexArray(0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

inline void SubwayRenderer::runBatchedSplatPass() {
    if (m_pendingSplats.empty()) {
        return;
    }

    SplatBatchUBOData batch{};
    batch.splatCount = static_cast<int>(std::min(m_pendingSplats.size(), static_cast<size_t>(kMaxSplatsPerFrame)));
    for (int i = 0; i < batch.splatCount; ++i) {
        const auto& s = m_pendingSplats[static_cast<size_t>(i)];
        batch.splats[i] = glm::vec4(s.screenPos.x, s.screenPos.y, s.radiusPx, s.isTeamA ? 1.0f : -1.0f);
    }

    glBindBuffer(GL_UNIFORM_BUFFER, m_splatUbo.id());
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(SplatBatchUBOData), &batch);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    // Render target is PaintAtlas FBO (uv_splat.vert outputs atlas UVs into gl_Position).
    glBindFramebuffer(GL_FRAMEBUFFER, m_paintAtlas.fboId());
    const int atlasRes = m_paintAtlas.atlasResolution();
    glViewport(0, 0, atlasRes, atlasRes);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    m_splatShader.use();
    detail::setMat4(m_splatShader, "uModel", glm::mat4(1.0f));
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_sceneDepthTex.id());

    if (m_subwayGpu.vao.valid()) {
        glBindVertexArray(m_subwayGpu.vao.id());
        for (const auto& sm : m_subwayGpu.subMeshes) {
            if (!sm.visible || !sm.paintable || sm.paintSlot < 0) {
                continue;
            }
            detail::setVec4(m_splatShader, "uAtlasRect", m_paintAtlas.tileRect(sm.paintSlot));
            drawSubMeshGeometry(sm);
        }
    }

    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_pendingSplats.clear();
}

inline void SubwayRenderer::runLitPass() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo.id());
    glViewport(0, 0, m_width, m_height);

    // Clear color only; keep Pass 1 depth intact for GL_LEQUAL zero-overdraw shading.
    glClearColor(0.06f, 0.07f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    m_litShader.use();
    detail::setVec3(m_litShader, "uLightPos", m_lightPos);
    detail::setVec3(m_litShader, "uLightColor", m_lightColor);
    detail::setVec3(m_litShader, "uAmbientColor", m_ambientColor);
    detail::setMat4(m_litShader, "uModel", glm::mat4(1.0f));
    detail::setMat4(m_litShader, "uNormalMat", glm::mat4(1.0f));

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_paintAtlas.textureId());

    auto drawPass = [&](bool transparentPass) {
        if (!m_subwayGpu.vao.valid()) {
            return;
        }
        glBindVertexArray(m_subwayGpu.vao.id());
        for (const auto& sm : m_subwayGpu.subMeshes) {
            if (!sm.visible) {
                continue;
            }
            const auto& mat = m_subwayGpu.materials[static_cast<size_t>(sm.materialIndex)];
            if (mat.usesTransparency != transparentPass) {
                continue;
            }

            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            detail::setVec2(m_litShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            detail::setVec3(m_litShader, "uBaseDiffuse", mat.def.diffuse);
            detail::setVec3(m_litShader, "uSpecularColor", mat.def.specular);
            detail::setFloat(m_litShader, "uShininess", mat.def.shininess);
            detail::setFloat(m_litShader, "uMaterialAlpha", mat.def.alpha);

            const bool canPaint = sm.paintable && sm.paintSlot >= 0;
            detail::setInt(m_litShader, "uPaintable", canPaint ? 1 : 0);
            if (canPaint) {
                detail::setVec4(m_litShader, "uAtlasRect", m_paintAtlas.tileRect(sm.paintSlot));
            }
            drawSubMeshGeometry(sm);
        }
    };

    drawPass(false);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    drawPass(true);

    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

inline void SubwayRenderer::renderFrame(float timeSeconds) {
    updateFrameUBO(timeSeconds);
    runDepthPrepass();
    runBatchedSplatPass();
    runLitPass();
}

inline void SubwayRenderer::blitToDefaultFramebuffer(int windowWidth, int windowHeight) {
    GLuint sourceTex = m_sceneColorTex.id();
    int isDepth = 0;
    if (m_debugViewMode == DebugViewMode::PaintAtlas) {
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
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sourceTex);

    glBindVertexArray(m_quadVao.id());
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    ShaderProgram::unuse();
}

inline void SubwayRenderer::readColorPixelsTopDown(std::vector<uint8_t>& outRgba) const {
    const size_t rowBytes = static_cast<size_t>(m_width) * 4;
    std::vector<uint8_t> bottomUp(rowBytes * static_cast<size_t>(m_height));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_sceneFbo.id());
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, bottomUp.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);

    outRgba.resize(bottomUp.size());
    for (int y = 0; y < m_height; ++y) {
        std::copy_n(
            bottomUp.data() + static_cast<size_t>(m_height - 1 - y) * rowBytes,
            rowBytes,
            outRgba.data() + static_cast<size_t>(y) * rowBytes);
    }
}

} // namespace renderlib
