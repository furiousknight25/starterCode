#pragma once

#include <utility>
#include <GL/glew.h>

namespace renderlib {

//perhaps look into using template + aliases, idk if I have time to learn that though
//I wonder why people use this naming scheme as glhandles

/// Move-only RAII wrapper for OpenGL buffer objects (VBO, EBO, UBO, PBO).
class GLBuffer {
public:
    GLBuffer() = default; // hm what is the default
    ~GLBuffer() { reset(); }//frees from gpu on reset

    GLBuffer(const GLBuffer&) = delete; // does not allow a constructer with a reference
    GLBuffer& operator=(const GLBuffer&) = delete; //does not allow assignment 

    GLBuffer(GLBuffer&& other) noexcept : m_id(std::exchange(other.m_id, 0)) {} //allows assignment with r values cus the r value bouta die, but hm, when does this realistically heppen
    GLBuffer& operator=(GLBuffer&& other) noexcept { //still kinda forgot how noexcept works
        if (this != &other) {
            reset();
            m_id = std::exchange(other.m_id, 0); //safe way to transfer ids, although I wonder why you would do this
        }
        return *this; //why return jut the pointer
    }

    void create() {
        reset(); //forces there to always be one version with this name
        glGenBuffers(1, &m_id);//keep in mind m_id is changed
    }

    void reset() {
        if (m_id != 0) {
            glDeleteBuffers(1, &m_id);//free from gpu mem
            m_id = 0;//clear the id
        }
    }

    GLuint id() const { return m_id; }
    bool valid() const { return m_id != 0; }

private:
    GLuint m_id = 0;
};

//EVERYTHING ELSE IS THA SAME
/// Move-only RAII wrapper for OpenGL Vertex Array Objects.
class GLVertexArray {
public:
    GLVertexArray() = default;
    ~GLVertexArray() { reset(); }

    GLVertexArray(const GLVertexArray&) = delete;
    GLVertexArray& operator=(const GLVertexArray&) = delete;

    GLVertexArray(GLVertexArray&& other) noexcept : m_id(std::exchange(other.m_id, 0)) {}
    GLVertexArray& operator=(GLVertexArray&& other) noexcept {
        if (this != &other) {
            reset();
            m_id = std::exchange(other.m_id, 0);
        }
        return *this;
    }

    void create() {
        reset();
        glGenVertexArrays(1, &m_id);
    }

    void reset() {
        if (m_id != 0) {
            glDeleteVertexArrays(1, &m_id);
            m_id = 0;
        }
    }

    
    GLuint id() const { return m_id; }
    bool valid() const { return m_id != 0; }

private:
    GLuint m_id = 0;
};

/// Move-only RAII wrapper for OpenGL Texture objects.
class GLTexture {
public:
    GLTexture() = default;
    ~GLTexture() { reset(); }

    GLTexture(const GLTexture&) = delete;
    GLTexture& operator=(const GLTexture&) = delete;

    GLTexture(GLTexture&& other) noexcept : m_id(std::exchange(other.m_id, 0)) {}
    GLTexture& operator=(GLTexture&& other) noexcept {
        if (this != &other) {
            reset();
            m_id = std::exchange(other.m_id, 0);
        }
        return *this;
    }

    void create() {
        reset();
        glGenTextures(1, &m_id);
    }

    void reset() {
        if (m_id != 0) {
            glDeleteTextures(1, &m_id);
            m_id = 0;
        }
    }

    GLuint id() const { return m_id; }
    bool valid() const { return m_id != 0; }

private:
    GLuint m_id = 0;
};

/// Move-only RAII wrapper for OpenGL Framebuffer Objects.
class GLFramebuffer {
public:
    GLFramebuffer() = default;
    ~GLFramebuffer() { reset(); }

    GLFramebuffer(const GLFramebuffer&) = delete;
    GLFramebuffer& operator=(const GLFramebuffer&) = delete;

    GLFramebuffer(GLFramebuffer&& other) noexcept : m_id(std::exchange(other.m_id, 0)) {}
    GLFramebuffer& operator=(GLFramebuffer&& other) noexcept {
        if (this != &other) {
            reset();
            m_id = std::exchange(other.m_id, 0);
        }
        return *this;
    }

    void create() {
        reset();
        glGenFramebuffers(1, &m_id);
    }

    void reset() {
        if (m_id != 0) {
            glDeleteFramebuffers(1, &m_id);
            m_id = 0;
        }
    }

    GLuint id() const { return m_id; }
    bool valid() const { return m_id != 0; }

private:
    GLuint m_id = 0;
};

/// Move-only RAII wrapper for OpenGL Renderbuffer Objects.
class GLRenderbuffer {
public:
    GLRenderbuffer() = default;
    ~GLRenderbuffer() { reset(); }

    GLRenderbuffer(const GLRenderbuffer&) = delete;
    GLRenderbuffer& operator=(const GLRenderbuffer&) = delete;

    GLRenderbuffer(GLRenderbuffer&& other) noexcept : m_id(std::exchange(other.m_id, 0)) {}
    GLRenderbuffer& operator=(GLRenderbuffer&& other) noexcept {
        if (this != &other) {
            reset();
            m_id = std::exchange(other.m_id, 0);
        }
        return *this;
    }

    void create() {
        reset();
        glGenRenderbuffers(1, &m_id);
    }

    void reset() {
        if (m_id != 0) {
            glDeleteRenderbuffers(1, &m_id);
            m_id = 0;
        }
    }

    GLuint id() const { return m_id; }
    bool valid() const { return m_id != 0; }

private:
    GLuint m_id = 0;
};

} // namespace renderlib

//GRAHHH HAHAH WAHHHHh