#pragma once

#include <string>
#include <unordered_map>
#include <GL/glew.h>

namespace renderlib {

/// Safe, RAII OpenGL shader program with cached uniform locations and UBO block bindings.
class ShaderProgram {
public:
    ShaderProgram() = default;
    ~ShaderProgram() { reset(); }

    ShaderProgram(const ShaderProgram&) = delete;
    ShaderProgram& operator=(const ShaderProgram&) = delete;

    ShaderProgram(ShaderProgram&& other) noexcept;
    ShaderProgram& operator=(ShaderProgram&& other) noexcept;

    /// Compiles and links vertex + fragment shaders from disk without exiting on failure.
    [[nodiscard]] bool loadFromFiles(const std::string& vertexPath,
                                     const std::string& fragmentPath,
                                     std::string& outError);

    /// Compiles and links vertex + fragment shaders from in-memory GLSL strings.
    [[nodiscard]] bool loadFromSource(const std::string& vertexSource,
                                      const std::string& fragmentSource,
                                      std::string& outError);

    void reset();
    void use() const { glUseProgram(m_program); }
    static void unuse() { glUseProgram(0); }

    /// Binds a named uniform block (if present in the program) to a fixed UBO binding index.
    void bindUniformBlock(const char* blockName, GLuint bindingPoint) const;

    /// Returns a cached uniform location (-1 if unused/optimized out).
    GLint uniformLocation(const std::string& name);

    GLuint id() const { return m_program; }
    bool valid() const { return m_program != 0; }

private:
    [[nodiscard]] bool compileShader(GLenum type, const std::string& src, GLuint& outShader, std::string& outError);

    GLuint m_program = 0;
    std::unordered_map<std::string, GLint> m_uniformCache;
};

} // namespace renderlib
