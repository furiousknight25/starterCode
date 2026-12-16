#pragma once

#include <atomic>
#include <string>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

namespace renderlib {

/// Manages an OpenGL 4.1 Core context via GLFW in either visible debug or hidden offscreen mode.
class GLContext {
public:
    GLContext() = default;// kinda forgot what default constructor does again
    ~GLContext();// wait why is the deconstructer just nothing here but put down there

    GLContext(const GLContext&) = delete; //removes the ability of assigning/copying glcontext
    GLContext& operator=(const GLContext&) = delete; //could I technically still do a rvalue creation of glcontext?

    /// Initializes GLFW/GLEW and creates a GL 4.1 Core window (hidden when visible == false).
    [[nodiscard]] bool init(int width, int height, const std::string& title, bool visible, std::string& outError);
    //my guess is that the window feature is the application that holds all of the processing

    /// Tears down the owned window and releases GLFW reference count.
    void shutdown();

    void makeCurrent();
    void swapBuffers();
    bool shouldClose() const;
    void pollEvents(); //interestingly still needed to close the window

    GLFWwindow* window() const { return m_window; }
    bool isValid() const { return m_window != nullptr; }
    bool isVisible() const { return m_visible; }

private:
    GLFWwindow* m_window = nullptr; //so the window isnt actually a window persay its just a place to hold the graphics? even if its not on a application window
    bool m_visible = false;
    bool m_ownsGlfwRef = false; //not sure what this means
};

// the context is the state machine inside of glfw window?? how the heck is this a state machine 

namespace detail {
inline std::atomic<int>& glfwRefCount() {//counts the OBJECTS of this class, not the windows, normally this would just be at one right?
    static std::atomic<int> count{0};
    return count;
}
} // namespace detail

inline GLContext::~GLContext() {
    shutdown();
}

inline bool GLContext::init(int width, int height, const std::string& title, bool visible, std::string& outError) {
    shutdown();

    if (detail::glfwRefCount().fetch_add(1) == 0) { //fetch_add(1)??
        if (!glfwInit()) {
            detail::glfwRefCount().fetch_sub(1); //fetch_sub??
            outError = "glfwInit() failed (no display or headless environment)";
            return false;
        }
    }
    m_ownsGlfwRef = true;
    m_visible = visible; //not visible when plugged into godot is my guess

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
        glfwSwapInterval(1); //swap interval?
    } else {
        // Offscreen context must never block on hidden-window VSync.
        glfwSwapInterval(0);
    }

    glewExperimental = GL_TRUE; // what is experimental again?
    GLenum glewErr = glewInit(); //connects all of the functions from the driver to opengl I believe
    // Clear benign GL_INVALID_ENUM sometimes emitted by glewInit on Core profiles.
    while (glGetError() != GL_NO_ERROR) {}
    if (glewErr != GLEW_OK) {
        outError = std::string("glewInit() failed: ") +
                   reinterpret_cast<const char*>(glewGetErrorString(glewErr)); //this syntax is nuts lmao
        shutdown();
        return false;
    }

    return true;
}

inline void GLContext::shutdown() {
    if (m_window) {
        glfwDestroyWindow(m_window);
        m_window = nullptr;
    }
    if (m_ownsGlfwRef) {
        m_ownsGlfwRef = false;
        if (detail::glfwRefCount().fetch_sub(1) == 1) {
            glfwTerminate();
        }
    }
}

inline void GLContext::makeCurrent() {
    if (m_window) {
        glfwMakeContextCurrent(m_window);
    }
}

inline void GLContext::swapBuffers() {
    if (m_window && m_visible) {
        glfwSwapBuffers(m_window);
    }
}

inline bool GLContext::shouldClose() const { //point of this?
    return m_window ? (glfwWindowShouldClose(m_window) != 0) : true;
}

inline void GLContext::pollEvents() {
    if (m_window) {
        glfwPollEvents();
    }
}

} // namespace renderlib
