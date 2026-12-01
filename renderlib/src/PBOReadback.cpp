#include "renderlib/PBOReadback.hpp"

#include <cstring>

namespace renderlib {

bool PBOReadback::init(int width, int height) {
    reset();
    if (width <= 0 || height <= 0) {
        return false;
    }
    m_width = width;
    m_height = height;
    const GLsizeiptr byteCount = static_cast<GLsizeiptr>(width) * height * 4;

    for (auto& pbo : m_pbos) {
        pbo.create();
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo.id());
        glBufferData(GL_PIXEL_PACK_BUFFER, byteCount, nullptr, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    m_writeIndex = 0;
    m_primed = false;
    return true;
}

void PBOReadback::reset() {
    m_pbos[0].reset();
    m_pbos[1].reset();
    m_width = 0;
    m_height = 0;
    m_writeIndex = 0;
    m_primed = false;
}

void PBOReadback::captureAndCopy(GLuint readFboId, std::vector<uint8_t>& outRgba) {
    if (m_width <= 0 || m_height <= 0 || !m_pbos[0].valid()) {
        return;
    }
    const size_t byteCount = static_cast<size_t>(m_width) * static_cast<size_t>(m_height) * 4;
    outRgba.resize(byteCount);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, readFboId);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);

    if (!m_primed) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, outRgba.data());
        // Prime PBO 0 asynchronously for the next frame.
        glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pbos[0].id());
        glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        m_writeIndex = 1;
        m_primed = true;
        return;
    }

    const int writeIdx = m_writeIndex;
    const int readIdx = 1 - m_writeIndex;

    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pbos[writeIdx].id());
    glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pbos[readIdx].id());
    if (const void* mapped = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, static_cast<GLsizeiptr>(byteCount), GL_MAP_READ_BIT)) {
        std::memcpy(outRgba.data(), mapped, byteCount);
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }

    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    m_writeIndex = 1 - m_writeIndex;
}

} // namespace renderlib
