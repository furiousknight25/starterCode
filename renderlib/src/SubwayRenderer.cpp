#include "renderlib/SubwayRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace renderlib {

namespace {
constexpr GLuint kFrameUboBinding = 0;
constexpr GLuint kLightUboBinding = 1;
constexpr GLuint kSplatUboBinding = 2;

void setMat4(ShaderProgram& prog, const char* name, const glm::mat4& m) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniformMatrix4fv(loc, 1, GL_FALSE, glm::value_ptr(m));
    }
}

void setVec2(ShaderProgram& prog, const char* name, const glm::vec2& v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform2fv(loc, 1, glm::value_ptr(v));
    }
}

void setVec3(ShaderProgram& prog, const char* name, const glm::vec3& v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform3fv(loc, 1, glm::value_ptr(v));
    }
}

void setVec4(ShaderProgram& prog, const char* name, const glm::vec4& v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform4fv(loc, 1, glm::value_ptr(v));
    }
}

void setFloat(ShaderProgram& prog, const char* name, float v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform1f(loc, v);
    }
}

void setInt(ShaderProgram& prog, const char* name, int v) {
    GLint loc = prog.uniformLocation(name);
    if (loc >= 0) {
        glUniform1i(loc, v);
    }
}

void flipRowsRGBA8(const uint8_t* src, uint8_t* dst, int w, int h) {
    const size_t rowBytes = static_cast<size_t>(w) * 4;
    for (int y = 0; y < h; ++y) {
        const uint8_t* srcRow = src + static_cast<size_t>(h - 1 - y) * rowBytes;
        uint8_t* dstRow = dst + static_cast<size_t>(y) * rowBytes;
        std::memcpy(dstRow, srcRow, rowBytes);
    }
}
} // namespace

bool SubwayRenderer::init(int width, int height, const std::string& shaderDir, std::string& outError) {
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
    glBindBufferBase(GL_UNIFORM_BUFFER, kFrameUboBinding, m_frameUbo.id());

    m_lightUbo.create();
    glBindBuffer(GL_UNIFORM_BUFFER, m_lightUbo.id());
    glBufferData(GL_UNIFORM_BUFFER, sizeof(LightUBOData), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, kLightUboBinding, m_lightUbo.id());

    m_splatUbo.create();
    glBindBuffer(GL_UNIFORM_BUFFER, m_splatUbo.id());
    glBufferData(GL_UNIFORM_BUFFER, sizeof(SplatBatchUBOData), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, kSplatUboBinding, m_splatUbo.id());

    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    createFullscreenQuad();
    m_whiteFallbackTex = createSolidTextureRGBA8(255, 255, 255, 255);
    m_seedTex = createSolidTextureRGBA8(0, 0, 0, 0);

    // 7x7 = 49 slots of 256x256 px (covers 40 subway objects + up to 9 enemy instances).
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

    setupDefaultLights();
    setCamera(glm::vec3(5.0f, 0.2f, 0.0f), glm::vec3(-8.0f, -0.3f, 0.0f), 50.0f);
    return true;
}

bool SubwayRenderer::resize(int width, int height, std::string& outError) {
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

bool SubwayRenderer::loadShaders(const std::string& shaderDir, std::string& outError) {
    const std::filesystem::path dir(shaderDir);

    if (!m_depthShader.loadFromFiles((dir / "depth_prepass.vert").string(),
                                     (dir / "depth_prepass.frag").string(),
                                     outError)) {
        return false;
    }
    m_depthShader.bindUniformBlock("FrameUBO", kFrameUboBinding);
    m_depthShader.use();
    setInt(m_depthShader, "uAlbedoTex", 0);

    if (!m_splatShader.loadFromFiles((dir / "uv_splat.vert").string(),
                                     (dir / "uv_splat.frag").string(),
                                     outError)) {
        return false;
    }
    m_splatShader.bindUniformBlock("FrameUBO", kFrameUboBinding);
    m_splatShader.bindUniformBlock("SplatBatchUBO", kSplatUboBinding);
    m_splatShader.use();
    setInt(m_splatShader, "uSceneDepthTex", 2);
    setInt(m_splatShader, "uSeedTex", 3);

    if (!m_litShader.loadFromFiles((dir / "subway_lit.vert").string(),
                                   (dir / "subway_lit.frag").string(),
                                   outError)) {
        return false;
    }
    m_litShader.bindUniformBlock("FrameUBO", kFrameUboBinding);
    m_litShader.bindUniformBlock("LightUBO", kLightUboBinding);
    m_litShader.use();
    setInt(m_litShader, "uAlbedoTex", 0);
    setInt(m_litShader, "uPaintAtlas", 1);

    if (!m_scoreShader.loadFromFiles((dir / "score_mask.vert").string(),
                                     (dir / "score_mask.frag").string(),
                                     outError)) {
        return false;
    }
    m_scoreShader.bindUniformBlock("FrameUBO", kFrameUboBinding);
    m_scoreShader.use();
    setInt(m_scoreShader, "uAlbedoTex", 0);
    setInt(m_scoreShader, "uPaintAtlas", 1);

    if (!m_quadShader.loadFromFiles((dir / "debug_quad.vert").string(),
                                    (dir / "debug_quad.frag").string(),
                                    outError)) {
        return false;
    }
    m_quadShader.use();
    setInt(m_quadShader, "uSourceTex", 0);

    ShaderProgram::unuse();
    return true;
}

bool SubwayRenderer::createRenderTargets(int width, int height, std::string& outError) {
    // Scene color + depth texture FBO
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

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

void SubwayRenderer::createFullscreenQuad() {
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

void SubwayRenderer::setupDefaultLights() {
    m_lightData = LightUBOData{};
    m_lightData.ambientColor = glm::vec4(0.22f, 0.23f, 0.25f, 1.0f);
    m_lightData.lightCount = 4;
    // Platform & foreground key light
    m_lightData.lights[0] = {glm::vec4(1.0f, 3.2f, 0.0f, 34.0f), glm::vec4(1.0f, 0.97f, 0.92f, 0.85f)};
    // Upper back wall & stair lights
    m_lightData.lights[1] = {glm::vec4(-8.5f, 3.6f, -3.5f, 22.0f), glm::vec4(0.90f, 0.94f, 1.0f, 0.55f)};
    m_lightData.lights[2] = {glm::vec4(-8.5f, 3.6f, 3.5f, 22.0f), glm::vec4(0.90f, 0.94f, 1.0f, 0.55f)};
    // Warm light inside the train car shop
    m_lightData.lights[3] = {glm::vec4(-7.8f, -0.7f, -1.5f, 14.0f), glm::vec4(1.0f, 0.86f, 0.68f, 0.95f)};

    glBindBuffer(GL_UNIFORM_BUFFER, m_lightUbo.id());
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(LightUBOData), &m_lightData);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

bool SubwayRenderer::loadSubwayScene(const std::string& objPath, std::string& outError) {
    SceneMeshCPU cpu;
    if (!parseObjWithObjects(objPath, cpu, outError)) {
        return false;
    }

    int maxObjectSlot = -1;
    for (const auto& sm : cpu.subMeshes) {
        maxObjectSlot = std::max(maxObjectSlot, sm.paintSlot);
    }
    const int neededSlots = std::max(49, maxObjectSlot + 1 + 12);
    if (neededSlots > m_paintAtlas.totalSlots()) {
        if (!m_paintAtlas.init(neededSlots, 256, outError)) {
            return false;
        }
    }

    if (!uploadSceneMeshGPU(cpu, m_nearestFilter, m_subwayGpu, outError)) {
        return false;
    }

    m_nextEnemySlotBase = maxObjectSlot + 1;
    m_freeEnemyPaintSlots.clear();
    for (int s = m_paintAtlas.totalSlots() - 1; s >= m_nextEnemySlotBase; --s) {
        m_freeEnemyPaintSlots.push_back(s);
    }
    m_paintAtlas.clearAll();
    return true;
}

bool SubwayRenderer::registerEnemyArchetype(const std::string& archetypeId,
                                            const std::string& objPath,
                                            float normalizeScale,
                                            std::string& outError) {
    SceneMeshCPU cpu;
    if (!parseObjWithObjects(objPath, cpu, outError)) {
        return false;
    }

    // Center and normalize enemy archetype around local origin.
    const glm::vec3 center = 0.5f * (cpu.globalBounds.min + cpu.globalBounds.max);
    const glm::vec3 ext = cpu.globalBounds.max - cpu.globalBounds.min;
    const float maxDim = std::max({ext.x, ext.y, ext.z, 1e-4f});
    const float scale = normalizeScale / maxDim;

    for (auto& v : cpu.vertices) {
        v.position = (v.position - center) * scale;
    }
    for (auto& sm : cpu.subMeshes) {
        sm.localBounds.min = (sm.localBounds.min - center) * scale;
        sm.localBounds.max = (sm.localBounds.max - center) * scale;
    }
    cpu.globalBounds.min = (cpu.globalBounds.min - center) * scale;
    cpu.globalBounds.max = (cpu.globalBounds.max - center) * scale;

    SceneMeshGPU gpu;
    if (!uploadSceneMeshGPU(cpu, m_nearestFilter, gpu, outError)) {
        return false;
    }
    m_enemyArchetypes[archetypeId] = std::move(gpu);
    return true;
}

int SubwayRenderer::allocateEnemyPaintSlot() {
    if (!m_freeEnemyPaintSlots.empty()) {
        int slot = m_freeEnemyPaintSlots.back();
        m_freeEnemyPaintSlots.pop_back();
        m_paintAtlas.clearSlot(slot);
        return slot;
    }
    return -1;
}

void SubwayRenderer::upsertEnemy(int id,
                                 const std::string& archetypeId,
                                 const glm::vec2& pos2d,
                                 const glm::vec3& rotEuler,
                                 float hurtFlash,
                                 float scale) {
    for (auto& e : m_enemies) {
        if (e.id == id) {
            e.archetypeId = archetypeId;
            e.pos2d = pos2d;
            e.rotEuler = rotEuler;
            e.hurtFlash = hurtFlash;
            e.scale = scale;
            e.active = true;
            return;
        }
    }

    EnemyInstance inst;
    inst.id = id;
    inst.archetypeId = archetypeId;
    inst.pos2d = pos2d;
    inst.rotEuler = rotEuler;
    inst.hurtFlash = hurtFlash;
    inst.scale = scale;
    inst.paintSlot = allocateEnemyPaintSlot();
    inst.active = true;
    m_enemies.push_back(std::move(inst));
}

void SubwayRenderer::removeEnemy(int id) {
    for (size_t i = 0; i < m_enemies.size(); ++i) {
        if (m_enemies[i].id == id) {
            if (m_enemies[i].paintSlot >= m_nextEnemySlotBase) {
                m_paintAtlas.clearSlot(m_enemies[i].paintSlot);
                m_freeEnemyPaintSlots.push_back(m_enemies[i].paintSlot);
            }
            m_enemies.erase(m_enemies.begin() + static_cast<ptrdiff_t>(i));
            return;
        }
    }
}

void SubwayRenderer::clearEnemies() {
    for (const auto& e : m_enemies) {
        if (e.paintSlot >= m_nextEnemySlotBase) {
            m_paintAtlas.clearSlot(e.paintSlot);
            m_freeEnemyPaintSlots.push_back(e.paintSlot);
        }
    }
    m_enemies.clear();
}

bool SubwayRenderer::setObjectVisible(const std::string& objectName, bool visible) {
    bool found = false;
    for (auto& sm : m_subwayGpu.subMeshes) {
        if (sm.objectName == objectName) {
            sm.visible = visible;
            found = true;
        }
    }
    return found;
}

bool SubwayRenderer::setObjectPaintable(const std::string& objectName, bool paintable) {
    bool found = false;
    for (auto& sm : m_subwayGpu.subMeshes) {
        if (sm.objectName == objectName) {
            sm.paintable = paintable;
            found = true;
        }
    }
    return found;
}

std::vector<std::string> SubwayRenderer::getObjectNames() const {
    std::vector<std::string> names;
    for (const auto& sm : m_subwayGpu.subMeshes) {
        if (std::find(names.begin(), names.end(), sm.objectName) == names.end()) {
            names.push_back(sm.objectName);
        }
    }
    return names;
}

void SubwayRenderer::setCamera(const glm::vec3& pos, const glm::vec3& target, float fovDeg) {
    m_camPos = pos;
    m_camTarget = target;
    m_camFovDeg = std::clamp(fovDeg, 15.0f, 120.0f);
}

void SubwayRenderer::setOrthoCamera(const glm::vec3& pos, const glm::vec3& target, float orthoHalfHeight) {
    m_camPos = pos;
    m_camTarget = target;
    m_orthographic = true;
    m_orthoHalfHeight = (orthoHalfHeight > 0.0f) ? orthoHalfHeight : -1.0f;
}

void SubwayRenderer::setOrthographic(bool enabled, float explicitHalfHeight) {
    m_orthographic = enabled;
    m_orthoHalfHeight = (explicitHalfHeight > 0.0f) ? explicitHalfHeight : -1.0f;
}

void SubwayRenderer::computeOrthoHalfExtents(float& outHalfW, float& outHalfH) const {
    const float aspect = static_cast<float>(m_width) / static_cast<float>(std::max(1, m_height));
    if (m_orthoHalfHeight > 0.0f) {
        outHalfH = m_orthoHalfHeight;
    } else {
        const float refDist = std::max(0.5f, glm::length(m_camTarget - m_camPos));
        outHalfH = refDist * std::tan(glm::radians(m_camFovDeg) * 0.5f);
    }
    outHalfW = outHalfH * aspect;
}

void SubwayRenderer::setCalibrated2DCamera(float fovDeg, const glm::vec3& worldOffset) {
    m_camFovDeg = fovDeg;
    m_camPos = glm::vec3(5.2f, 0.10f, 0.06f) + worldOffset;
    m_camTarget = glm::vec3(-8.5f, 0.10f, 0.06f) + worldOffset;
}

void SubwayRenderer::setCameraShake(const glm::vec2& offset2d, float rollRad) {
    m_shakeOffset2d = offset2d;
    m_shakeRollRad = rollRad;
}

void SubwayRenderer::splatInk(const glm::vec2& screenPosTopLeft, float radiusPx, bool isWhite) {
    if (m_pendingSplats.size() >= static_cast<size_t>(kMaxSplatsPerFrame)) {
        return;
    }
    m_pendingSplats.push_back(InkSplatCmd{screenPosTopLeft, std::max(1.0f, radiusPx), isWhite});
}

void SubwayRenderer::resetInk() {
    m_paintAtlas.clearAll();
    m_pendingSplats.clear();
    m_hasPendingSeed = false;
}

bool SubwayRenderer::seedInkFromImage(const uint8_t* rgba, int imgW, int imgH, std::string& outError) {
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

void SubwayRenderer::setTextureFilterNearest(bool nearest) {
    m_nearestFilter = nearest;
    setMaterialsTextureFilter(m_subwayGpu, nearest);
    for (auto& kv : m_enemyArchetypes) {
        setMaterialsTextureFilter(kv.second, nearest);
    }
}

void SubwayRenderer::updateFrameUBO(float timeSeconds) {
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

glm::vec3 SubwayRenderer::screen2DToWorldAtZ(const glm::vec2& screenPosTopLeft, float zPlaneDist) const {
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

glm::vec2 SubwayRenderer::worldToScreen2D(const glm::vec3& worldPos) const {
    glm::vec4 clip = m_projMat * m_viewMat * glm::vec4(worldPos, 1.0f);
    if (clip.w <= 1e-5f) {
        return glm::vec2(-1.0f);
    }
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    return glm::vec2(
        (ndc.x * 0.5f + 0.5f) * static_cast<float>(m_width),
        (1.0f - (ndc.y * 0.5f + 0.5f)) * static_cast<float>(m_height));
}

glm::mat4 SubwayRenderer::computeEnemyModelMatrix(const EnemyInstance& enemy) const {
    // Map Godot 2D coordinates (0..width, 0..height) onto the calibrated foreground plane (dist = 10.5).
    const float enemyPlaneDist = 10.5f + enemy.zDepth;
    const glm::vec3 worldPos = screen2DToWorldAtZ(enemy.pos2d, enemyPlaneDist);

    const glm::vec3 forward = glm::normalize(m_camTarget - m_camPos);
    const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 up = glm::cross(right, forward);

    // Orient local +Z toward camera so 3D enemy models face the arena cleanly.
    glm::mat4 basis(1.0f);
    basis[0] = glm::vec4(right, 0.0f);
    basis[1] = glm::vec4(up, 0.0f);
    basis[2] = glm::vec4(-forward, 0.0f);

    glm::mat4 model = glm::translate(glm::mat4(1.0f), worldPos) * basis;
    model = glm::rotate(model, enemy.rotEuler.y, glm::vec3(0.0f, 1.0f, 0.0f));
    model = glm::rotate(model, enemy.rotEuler.x, glm::vec3(1.0f, 0.0f, 0.0f));
    model = glm::rotate(model, enemy.rotEuler.z, glm::vec3(0.0f, 0.0f, 1.0f));
    model = glm::scale(model, glm::vec3(enemy.scale));
    return model;
}

bool SubwayRenderer::screenAABBIntersectsAnySplat(const AABB& localBounds, const glm::mat4& modelMat) const {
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

void SubwayRenderer::drawSubMeshGeometry(const SceneMeshGPU& mesh, const SubMeshDef& sm) {
    (void)mesh;
    glDrawElements(GL_TRIANGLES,
                   static_cast<GLsizei>(sm.indexCount),
                   GL_UNSIGNED_INT,
                   reinterpret_cast<const void*>(static_cast<uintptr_t>(sm.indexOffset) * sizeof(uint32_t)));
}

void SubwayRenderer::runDepthPrepass() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo.id());
    glViewport(0, 0, m_width, m_height);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    glClear(GL_DEPTH_BUFFER_BIT);

    m_depthShader.use();
    const glm::mat4 identityModel(1.0f);

    if (m_subwayGpu.vao.valid()) {
        glBindVertexArray(m_subwayGpu.vao.id());
        setMat4(m_depthShader, "uModel", identityModel);
        for (const auto& sm : m_subwayGpu.subMeshes) {
            if (!sm.visible) {
                continue;
            }
            const auto& mat = m_subwayGpu.materials[static_cast<size_t>(sm.materialIndex)];
            if (mat.usesTransparency) {
                continue; // Do not let glass block depth prepass for walls/seats behind it.
            }
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            setVec2(m_depthShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            setFloat(m_depthShader, "uMaterialAlpha", mat.def.alpha);
            drawSubMeshGeometry(m_subwayGpu, sm);
        }
    }

    for (const auto& enemy : m_enemies) {
        if (!enemy.active) {
            continue;
        }
        auto it = m_enemyArchetypes.find(enemy.archetypeId);
        if (it == m_enemyArchetypes.end() || !it->second.vao.valid()) {
            continue;
        }
        const SceneMeshGPU& gpu = it->second;
        glBindVertexArray(gpu.vao.id());
        setMat4(m_depthShader, "uModel", computeEnemyModelMatrix(enemy));
        for (const auto& sm : gpu.subMeshes) {
            if (!sm.visible) {
                continue;
            }
            const auto& mat = gpu.materials[static_cast<size_t>(sm.materialIndex)];
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            setVec2(m_depthShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            setFloat(m_depthShader, "uMaterialAlpha", mat.def.alpha);
            drawSubMeshGeometry(gpu, sm);
        }
    }

    glBindVertexArray(0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

void SubwayRenderer::runBatchedSplatPass() {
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
    setInt(m_splatShader, "uUseSeedTex", m_hasPendingSeed ? 1 : 0);

    const glm::mat4 identityModel(1.0f);
    if (m_subwayGpu.vao.valid()) {
        glBindVertexArray(m_subwayGpu.vao.id());
        setMat4(m_splatShader, "uModel", identityModel);
        for (const auto& sm : m_subwayGpu.subMeshes) {
            if (!sm.visible || !sm.paintable || sm.paintSlot < 0) {
                continue;
            }
            if (!screenAABBIntersectsAnySplat(sm.localBounds, identityModel)) {
                continue;
            }
            setVec4(m_splatShader, "uAtlasRect", m_paintAtlas.tileRect(sm.paintSlot));
            drawSubMeshGeometry(m_subwayGpu, sm);
        }
    }

    for (const auto& enemy : m_enemies) {
        if (!enemy.active || enemy.paintSlot < 0) {
            continue;
        }
        auto it = m_enemyArchetypes.find(enemy.archetypeId);
        if (it == m_enemyArchetypes.end() || !it->second.vao.valid()) {
            continue;
        }
        const SceneMeshGPU& gpu = it->second;
        const glm::mat4 modelMat = computeEnemyModelMatrix(enemy);
        if (!screenAABBIntersectsAnySplat(gpu.globalBounds, modelMat)) {
            continue;
        }
        glBindVertexArray(gpu.vao.id());
        setMat4(m_splatShader, "uModel", modelMat);
        setVec4(m_splatShader, "uAtlasRect", m_paintAtlas.tileRect(enemy.paintSlot));
        for (const auto& sm : gpu.subMeshes) {
            if (sm.visible && sm.paintable) {
                drawSubMeshGeometry(gpu, sm);
            }
        }
    }

    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_pendingSplats.clear();
    m_hasPendingSeed = false;
}

void SubwayRenderer::runLitPass() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo.id());
    glViewport(0, 0, m_width, m_height);

    glClearColor(0.06f, 0.07f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    m_litShader.use();
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_paintAtlas.textureId());

    auto drawMeshPass = [&](const SceneMeshGPU& mesh,
                            const glm::mat4& modelMat,
                            float hurtFlash,
                            int overridePaintSlot,
                            bool transparentPass) {
        if (!mesh.vao.valid()) {
            return;
        }
        glBindVertexArray(mesh.vao.id());
        const glm::mat4 normalMat = glm::transpose(glm::inverse(modelMat));
        setMat4(m_litShader, "uModel", modelMat);
        setMat4(m_litShader, "uNormalMat", normalMat);
        setFloat(m_litShader, "uHurtFlash", hurtFlash);
        setInt(m_litShader, "uOpaquePass", transparentPass ? 0 : 1);

        for (const auto& sm : mesh.subMeshes) {
            if (!sm.visible) {
                continue;
            }
            const auto& mat = mesh.materials[static_cast<size_t>(sm.materialIndex)];
            if (mat.usesTransparency != transparentPass) {
                continue;
            }

            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            setVec2(m_litShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            setVec3(m_litShader, "uBaseDiffuse", mat.def.diffuse);
            setVec3(m_litShader, "uSpecularColor", mat.def.specular);
            setFloat(m_litShader, "uShininess", mat.def.shininess);
            setFloat(m_litShader, "uMaterialAlpha", mat.def.alpha);

            const int slot = (overridePaintSlot >= 0) ? overridePaintSlot : sm.paintSlot;
            const bool canPaint = sm.paintable && slot >= 0;
            setInt(m_litShader, "uPaintable", canPaint ? 1 : 0);
            if (canPaint) {
                setVec4(m_litShader, "uAtlasRect", m_paintAtlas.tileRect(slot));
            }

            drawSubMeshGeometry(mesh, sm);
        }
    };

    const glm::mat4 identityModel(1.0f);

    // Opaque pass (zero overdraw against Z-prepass)
    drawMeshPass(m_subwayGpu, identityModel, 0.0f, -1, false);
    for (const auto& enemy : m_enemies) {
        if (!enemy.active) {
            continue;
        }
        auto it = m_enemyArchetypes.find(enemy.archetypeId);
        if (it != m_enemyArchetypes.end()) {
            drawMeshPass(it->second, computeEnemyModelMatrix(enemy), enemy.hurtFlash, enemy.paintSlot, false);
        }
    }

    // Translucent pass (e.g., glass windows)
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    drawMeshPass(m_subwayGpu, identityModel, 0.0f, -1, true);
    for (const auto& enemy : m_enemies) {
        if (!enemy.active) {
            continue;
        }
        auto it = m_enemyArchetypes.find(enemy.archetypeId);
        if (it != m_enemyArchetypes.end()) {
            drawMeshPass(it->second, computeEnemyModelMatrix(enemy), enemy.hurtFlash, enemy.paintSlot, true);
        }
    }

    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void SubwayRenderer::renderFrame(float timeSeconds) {
    updateFrameUBO(timeSeconds);
    runDepthPrepass();
    runBatchedSplatPass();
    runLitPass();
}

void SubwayRenderer::computeInkCounts(int& outWhitePixels,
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

    auto drawScoreMesh = [&](const SceneMeshGPU& mesh, const glm::mat4& modelMat, int overrideSlot) {
        if (!mesh.vao.valid()) {
            return;
        }
        glBindVertexArray(mesh.vao.id());
        setMat4(m_scoreShader, "uModel", modelMat);
        for (const auto& sm : mesh.subMeshes) {
            if (!sm.visible) {
                continue;
            }
            const auto& mat = mesh.materials[static_cast<size_t>(sm.materialIndex)];
            if (mat.usesTransparency) {
                continue;
            }
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mat.albedoTex.id());
            setVec2(m_scoreShader, "uAlbedoUVScale", mat.def.albedoUVScale);
            setFloat(m_scoreShader, "uMaterialAlpha", mat.def.alpha);

            const int slot = (overrideSlot >= 0) ? overrideSlot : sm.paintSlot;
            const bool canPaint = sm.paintable && slot >= 0;
            setInt(m_scoreShader, "uPaintable", canPaint ? 1 : 0);
            if (canPaint) {
                setVec4(m_scoreShader, "uAtlasRect", m_paintAtlas.tileRect(slot));
            }
            drawSubMeshGeometry(mesh, sm);
        }
    };

    drawScoreMesh(m_subwayGpu, glm::mat4(1.0f), -1);
    for (const auto& enemy : m_enemies) {
        if (!enemy.active) {
            continue;
        }
        auto it = m_enemyArchetypes.find(enemy.archetypeId);
        if (it != m_enemyArchetypes.end()) {
            drawScoreMesh(it->second, computeEnemyModelMatrix(enemy), enemy.paintSlot);
        }
    }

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
        flipRowsRGBA8(raw.data(), outMaskRgba->data(), kScoreWidth, kScoreHeight);
    }
}

void SubwayRenderer::blitToDefaultFramebuffer(int windowWidth, int windowHeight) {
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
    setInt(m_quadShader, "uIsDepth", isDepth);
    setInt(m_quadShader, "uIsOrtho", m_orthographic ? 1 : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sourceTex);

    glBindVertexArray(m_quadVao.id());
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    ShaderProgram::unuse();
}

void SubwayRenderer::readDisplayPixels(std::vector<uint8_t>& outRgba) {
    std::vector<uint8_t> bottomUp;
    m_pboReadback.captureAndCopy(m_sceneFbo.id(), bottomUp);
    if (bottomUp.size() == static_cast<size_t>(m_width) * m_height * 4) {
        outRgba.resize(bottomUp.size());
        flipRowsRGBA8(bottomUp.data(), outRgba.data(), m_width, m_height);
    }
}

void SubwayRenderer::readDisplayPixelsSync(std::vector<uint8_t>& outRgba) const {
    const size_t byteCount = static_cast<size_t>(m_width) * m_height * 4;
    std::vector<uint8_t> bottomUp(byteCount);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_sceneFbo.id());
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, bottomUp.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);

    outRgba.resize(byteCount);
    flipRowsRGBA8(bottomUp.data(), outRgba.data(), m_width, m_height);
}

} // namespace renderlib
