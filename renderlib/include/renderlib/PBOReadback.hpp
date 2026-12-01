#pragma once

#include <cstdint>
#include <vector>
#include <GL/glew.h>
#include "renderlib/GLHandles.hpp"

namespace renderlib {

/// Double-buffered Pixel Buffer Object (GL_PIXEL_PACK_BUFFER) for non-blocking RGBA8 readback.
class PBOReadback {
public:
    PBOReadback() = default;

    [[nodiscard]] bool init(int width, int height);
    void reset();

    /// Captures from bound GL_READ_FRAMEBUFFER color attachment 0; copies previous frame into outRgba.
    /// On the first call (priming frame), performs one synchronous capture so outRgba is valid immediately.
    void captureAndCopy(GLuint readFboId, std::vector<uint8_t>& outRgba);

    int width() const { return m_width; }
    int height() const { return m_height; }

private:
    GLBuffer m_pbos[2];
    int m_width = 0;
    int m_height = 0;
    int m_writeIndex = 0;
    bool m_primed = false;
};

} // namespace renderlib
