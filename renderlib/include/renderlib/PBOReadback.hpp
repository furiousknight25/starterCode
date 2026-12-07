#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include <GL/glew.h>

#include "renderlib/GLHandles.hpp"

namespace renderlib {

/// Triple-buffered Pixel Buffer Object (GL_PIXEL_PACK_BUFFER) with GLsync fences for non-blocking RGBA8 readback.
class PBOReadback {
public:
    static constexpr int kPboCount = 3;

    PBOReadback() = default;
    ~PBOReadback() { reset(); }

    PBOReadback(const PBOReadback&) = delete;
    PBOReadback& operator=(const PBOReadback&) = delete;

    [[nodiscard]] bool init(int width, int height);
    void reset();

    /// Captures from readFboId color attachment 0 and copies a completed (2 frames behind) capture straight into dstPtr.
    /// Returns true if dstPtr was updated with pixel data; returns false during the 1-frame ring prime step.
    bool captureAndCopyDirect(GLuint readFboId, uint8_t* dstPtr, size_t dstBytes);

    /// Vector convenience wrapper (always ensures outRgba contains valid pixels).
    void captureAndCopy(GLuint readFboId, std::vector<uint8_t>& outRgba);

    int width() const { return m_width; }
    int height() const { return m_height; }

private:
    GLBuffer m_pbos[kPboCount];
    GLsync m_fences[kPboCount] = {nullptr, nullptr, nullptr};
    int m_width = 0;
    int m_height = 0;
    int m_writeIndex = 0;
    int m_framesQueued = 0;
};

inline bool PBOReadback::init(int width, int height) {
    reset();
    if (width <= 0 || height <= 0) {
        return false;
    }
    m_width = width;
    m_height = height;
    const GLsizeiptr byteCount = static_cast<GLsizeiptr>(width) * height * 4;

    for (int i = 0; i < kPboCount; ++i) {
        m_pbos[i].create();
        glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pbos[i].id());
        glBufferData(GL_PIXEL_PACK_BUFFER, byteCount, nullptr, GL_STREAM_READ);
        m_fences[i] = nullptr;
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    m_writeIndex = 0;
    m_framesQueued = 0;
    return true;
}

inline void PBOReadback::reset() {
    for (int i = 0; i < kPboCount; ++i) {
        if (m_fences[i] != nullptr) {
            glDeleteSync(m_fences[i]);
            m_fences[i] = nullptr;
        }
        m_pbos[i].reset();
    }
    m_width = 0;
    m_height = 0;
    m_writeIndex = 0;
    m_framesQueued = 0;
}

inline bool PBOReadback::captureAndCopyDirect(GLuint readFboId, uint8_t* dstPtr, size_t dstBytes) {
    if (m_width <= 0 || m_height <= 0 || !m_pbos[0].valid() || dstPtr == nullptr) {
        return false;
    }
    const size_t byteCount = static_cast<size_t>(m_width) * static_cast<size_t>(m_height) * 4;
    if (dstBytes < byteCount) {
        return false;
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, readFboId);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);

    if (m_framesQueued == 0) {
        // Call 0: provide an immediate first frame and prime PBO 0 asynchronously.
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, dstPtr);

        glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pbos[0].id());
        glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        m_fences[0] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        glFlush();

        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        m_writeIndex = 1;
        m_framesQueued = 1;
        return true;
    }

    if (m_framesQueued == 1) {
        // Call 1: prime PBO 1 without stalling on PBO 0 yet so steady state stays 2 frames behind.
        glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pbos[1].id());
        glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        m_fences[1] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        glFlush();

        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        m_writeIndex = 2;
        m_framesQueued = 2;
        return false;
    }

    const int writeIdx = m_writeIndex;
    const int readIdx = (m_writeIndex + 1) % kPboCount;

    if (m_fences[writeIdx] != nullptr) {
        glDeleteSync(m_fences[writeIdx]);
        m_fences[writeIdx] = nullptr;
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pbos[writeIdx].id());
    glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    m_fences[writeIdx] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    // Flush queued commands now so the DMA transfer overlaps with CPU work instead of waiting until next frame.
    glFlush();

    if (m_fences[readIdx] != nullptr) {
        GLenum waitRes = glClientWaitSync(m_fences[readIdx], GL_SYNC_FLUSH_COMMANDS_BIT, 0);
        if (waitRes == GL_TIMEOUT_EXPIRED) {
            glClientWaitSync(m_fences[readIdx], GL_SYNC_FLUSH_COMMANDS_BIT, 16000000ULL);
        }
        glDeleteSync(m_fences[readIdx]);
        m_fences[readIdx] = nullptr;
    }

    bool copied = false;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pbos[readIdx].id());
    if (const void* mapped = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, static_cast<GLsizeiptr>(byteCount), GL_MAP_READ_BIT)) {
        std::memcpy(dstPtr, mapped, byteCount);
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        copied = true;
    }

    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    m_writeIndex = (m_writeIndex + 1) % kPboCount;
    return copied;
}

inline void PBOReadback::captureAndCopy(GLuint readFboId, std::vector<uint8_t>& outRgba) {
    if (m_width <= 0 || m_height <= 0 || !m_pbos[0].valid()) {
        return;
    }
    const size_t byteCount = static_cast<size_t>(m_width) * static_cast<size_t>(m_height) * 4;
    outRgba.resize(byteCount);
    if (!captureAndCopyDirect(readFboId, outRgba.data(), byteCount)) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, readFboId);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, outRgba.data());
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    }
}

} // namespace renderlib
