#pragma once

#include <algorithm>
#include <cmath>
#include <string>

#include <glm/glm.hpp>
#include <GL/glew.h>

#include "renderlib/GLHandles.hpp"

namespace renderlib {

/// Virtual grid-atlas FBO keeping per-object [0..1] UVs isolated in one GL_RGBA8 texture.
class PaintAtlas {
public:
    PaintAtlas() = default;

    /// Allocates an atlas with at least minSlots square tiles of tileSizePx each.
    //why is this defined here but theres another init below?
    [[nodiscard]] bool init(int minSlots, int tileSizePx, std::string& outError);

    void clearAll();
    void clearSlot(int slotIndex);

    /// Returns vec4(offsetX, offsetY, scaleX, scaleY) with padding margin inside the tile.
    glm::vec4 tileRect(int slotIndex) const;

    int totalSlots() const { return m_gridDim * m_gridDim; } //sltos?
    int atlasResolution() const { return m_gridDim * m_tileSizePx; } //wdym by atlas
    GLuint fboId() const { return m_fbo.id(); } //is the paintatlass holding one fbo?
    GLuint textureId() const { return m_texture.id(); } // what single texture?

private:
    GLFramebuffer m_fbo;
    GLTexture m_texture;
    int m_gridDim = 0; //ok so its a grid of squares, why should we call it dim
    int m_tileSizePx = 0;
};

inline bool PaintAtlas::init(int minSlots, int tileSizePx, std::string& outError) {
    if (minSlots <= 0 || tileSizePx <= 0) {
        outError = "PaintAtlas::init invalid parameters";
        return false;
    }

    m_tileSizePx = tileSizePx;
    m_gridDim = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(minSlots)))); //CRAZY syntax woah, what does grimdim even mean
    const int atlasRes = m_gridDim * m_tileSizePx;

    m_texture.create();
    glBindTexture(GL_TEXTURE_2D, m_texture.id()); //this texture only hold the ink? also does this combine all of hte uvs from everyone?
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, atlasRes, atlasRes, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_fbo.create();
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo.id()); //look at the fbo
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture.id(), 0); //new gl function to me?
    GLenum drawBuf = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &drawBuf); //hm how what is it drawing even

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        outError = "PaintAtlas FBO incomplete";
        m_fbo.reset();
        m_texture.reset();
        return false;
    }

    clearAll();
    return true;
}

inline void PaintAtlas::clearAll() {
    if (!m_fbo.valid()) {
        return;
    }
    const int atlasRes = atlasResolution();
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo.id());
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, atlasRes, atlasRes);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

inline void PaintAtlas::clearSlot(int slotIndex) {
    if (!m_fbo.valid() || slotIndex < 0 || slotIndex >= totalSlots()) {
        return;
    }
    const int col = slotIndex % m_gridDim;// 2d array flattened, this gives us cord
    const int row = slotIndex / m_gridDim; //apparantly int division = floor, gotta derrive this sometime  
    //I dont think this is a pixel index though, it might just be some kind of square index
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo.id());
    glEnable(GL_SCISSOR_TEST);
    glScissor(col * m_tileSizePx, row * m_tileSizePx, m_tileSizePx, m_tileSizePx); //cuts the stuff outside of viewport I think
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

inline glm::vec4 PaintAtlas::tileRect(int slotIndex) const { // transforms the "local" pixels to global
    if (slotIndex < 0 || slotIndex >= totalSlots() || m_gridDim <= 0) {
        return glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
    }
    const int col = slotIndex % m_gridDim;
    const int row = slotIndex / m_gridDim;
    const float cellSize = 1.0f / static_cast<float>(m_gridDim);
    // 2-pixel gutter prevents neighboring tiles from bleeding at clamped UV edges.
    const float gutter = 2.0f / static_cast<float>(atlasResolution());
    const float scale = std::max(0.001f, cellSize - 2.0f * gutter);
    return glm::vec4(
        static_cast<float>(col) * cellSize + gutter,
        static_cast<float>(row) * cellSize + gutter,
        scale,
        scale
    );
}

} // namespace renderlib
