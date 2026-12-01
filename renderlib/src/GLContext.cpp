#include "renderlib/GLContext.hpp"

#include <atomic>
#include <GL/glew.h>
#include <GLFW/glfw3.h>

namespace renderlib {

namespace {
std::atomic<int> g_glfwRefCount{0};
} // namespace

GLContext::~GLContext() {
    shutdown();
}

bool GLContext::init(int width, int height, const std::string& title, bool visible, std::string& outError) {
    shutdown();

    if (g_glfwRefCount.fetch_add(1) == 0) {
        if (!glfwInit()) {
            g_glfwRefCount.fetch_sub(1);
            outError = "glfwInit() failed (no display or headless environment)";
            return false;
        }
    }
    m_ownsGlfwRef = true;
    m_visible = visible;

    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    glfwWindowHint(GLFW_VISIBLE, visible ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);

    m_window = glfwCreateWindow(width, height, title.c_str(), nullptr, nullptr);
    if (!m_window) {
        outError = "glfwCreateWindow() failed for OpenGL 4.1 Core";
        shutdown();
        return false;
    }

    glfwMakeContextCurrent(m_window);
    if (visible) {
        glfwSwapInterval(1);
    } else {
        // Offscreen context must never block on hidden-window VSync.
        glfwSwapInterval(0);
    }

    glewExperimental = GL_TRUE;
    GLenum glewErr = glewInit();
    // Clear benign GL_INVALID_ENUM sometimes emitted by glewInit on Core profiles.
    while (glGetError() != GL_NO_ERROR) {}
    if (glewErr != GLEW_OK) {
        outError = std::string("glewInit() failed: ") +
                   reinterpret_cast<const char*>(glewGetErrorString(glewErr));
        shutdown();
        return false;
    }

    return true;
}

void GLContext::shutdown() {
    if (m_window) {
        glfwDestroyWindow(m_window);
        m_window = nullptr;
    }
    if (m_ownsGlfwRef) {
        m_ownsGlfwRef = false;
        if (g_glfwRefCount.fetch_sub(1) == 1) {
            glfwTerminate();
        }
    }
}

void GLContext::makeCurrent() {
    if (m_window) {
        glfwMakeContextCurrent(m_window);
    }
}

void GLContext::swapBuffers() {
    if (m_window && m_visible) {
        glfwSwapBuffers(m_window);
    }
}

bool GLContext::shouldClose() const {
    return m_window ? (glfwWindowShouldClose(m_window) != 0) : true;
}

void GLContext::pollEvents() {
    if (m_window) {
        glfwPollEvents();
    }
}

} // namespace renderlib
