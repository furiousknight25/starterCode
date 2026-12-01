#pragma once

#include <string>

struct GLFWwindow;

namespace renderlib {

/// Manages an OpenGL 4.1 Core context via GLFW in either visible debug or hidden offscreen mode.
class GLContext {
public:
    GLContext() = default;
    ~GLContext();

    GLContext(const GLContext&) = delete;
    GLContext& operator=(const GLContext&) = delete;

    /// Initializes GLFW/GLEW and creates a GL 4.1 Core window (hidden when visible == false).
    [[nodiscard]] bool init(int width, int height, const std::string& title, bool visible, std::string& outError);

    /// Tears down the owned window and releases GLFW reference count.
    void shutdown();

    void makeCurrent();
    void swapBuffers();
    bool shouldClose() const;
    void pollEvents();

    GLFWwindow* window() const { return m_window; }
    bool isValid() const { return m_window != nullptr; }
    bool isVisible() const { return m_visible; }

private:
    GLFWwindow* m_window = nullptr;
    bool m_visible = false;
    bool m_ownsGlfwRef = false;
};

} // namespace renderlib
