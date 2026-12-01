#pragma once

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
    [[nodiscard]] bool init(int minSlots, int tileSizePx, std::string& outError);

    void clearAll();
    void clearSlot(int slotIndex);

    /// Returns vec4(offsetX, offsetY, scaleX, scaleY) with padding margin inside the tile.
    glm::vec4 tileRect(int slotIndex) const;

    int totalSlots() const { return m_gridDim * m_gridDim; }
    int atlasResolution() const { return m_gridDim * m_tileSizePx; }
    GLuint fboId() const { return m_fbo.id(); }
    GLuint textureId() const { return m_texture.id(); }

private:
    GLFramebuffer m_fbo;
    GLTexture m_texture;
    int m_gridDim = 0;
    int m_tileSizePx = 0;
};

} // namespace renderlib
