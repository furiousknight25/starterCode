#include "renderlib/ShaderProgram.hpp"

#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

namespace renderlib {

namespace {
bool readTextFile(const std::string& path, std::string& outText, std::string& outError) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        outError = "Failed to open shader file: " + path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    outText = oss.str();
    return true;
}
} // namespace

ShaderProgram::ShaderProgram(ShaderProgram&& other) noexcept
    : m_program(std::exchange(other.m_program, 0)),
      m_uniformCache(std::move(other.m_uniformCache)) {}

ShaderProgram& ShaderProgram::operator=(ShaderProgram&& other) noexcept {
    if (this != &other) {
        reset();
        m_program = std::exchange(other.m_program, 0);
        m_uniformCache = std::move(other.m_uniformCache);
    }
    return *this;
}

void ShaderProgram::reset() {
    if (m_program != 0) {
        glDeleteProgram(m_program);
        m_program = 0;
    }
    m_uniformCache.clear();
}

bool ShaderProgram::compileShader(GLenum type, const std::string& src, GLuint& outShader, std::string& outError) {
    GLuint shader = glCreateShader(type);
    if (shader == 0) {
        outError = "glCreateShader failed";
        return false;
    }

    const char* cstr = src.c_str();
    const GLint len = static_cast<GLint>(src.size());
    glShaderSource(shader, 1, &cstr, &len);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled == GL_FALSE) {
        GLint logLen = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
        std::vector<char> log(static_cast<size_t>(std::max(1, logLen)), '\0');
        glGetShaderInfoLog(shader, logLen, nullptr, log.data());
        outError = std::string("Shader compile error: ") + log.data();
        glDeleteShader(shader);
        return false;
    }

    outShader = shader;
    return true;
}

bool ShaderProgram::loadFromFiles(const std::string& vertexPath,
                                  const std::string& fragmentPath,
                                  std::string& outError) {
    std::string vsSrc;
    std::string fsSrc;
    if (!readTextFile(vertexPath, vsSrc, outError)) {
        return false;
    }
    if (!readTextFile(fragmentPath, fsSrc, outError)) {
        return false;
    }
    if (!loadFromSource(vsSrc, fsSrc, outError)) {
        outError = "[" + vertexPath + " | " + fragmentPath + "] " + outError;
        return false;
    }
    return true;
}

bool ShaderProgram::loadFromSource(const std::string& vertexSource,
                                   const std::string& fragmentSource,
                                   std::string& outError) {
    reset();

    GLuint vs = 0;
    GLuint fs = 0;
    if (!compileShader(GL_VERTEX_SHADER, vertexSource, vs, outError)) {
        return false;
    }
    if (!compileShader(GL_FRAGMENT_SHADER, fragmentSource, fs, outError)) {
        glDeleteShader(vs);
        return false;
    }

    GLuint prog = glCreateProgram();
    if (prog == 0) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        outError = "glCreateProgram failed";
        return false;
    }

    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);

    // Shader objects can be flagged for deletion right after linking.
    glDetachShader(prog, vs);
    glDetachShader(prog, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (linked == GL_FALSE) {
        GLint logLen = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &logLen);
        std::vector<char> log(static_cast<size_t>(std::max(1, logLen)), '\0');
        glGetProgramInfoLog(prog, logLen, nullptr, log.data());
        outError = std::string("Program link error: ") + log.data();
        glDeleteProgram(prog);
        return false;
    }

    m_program = prog;
    return true;
}

void ShaderProgram::bindUniformBlock(const char* blockName, GLuint bindingPoint) const {
    if (m_program == 0) {
        return;
    }
    GLuint idx = glGetUniformBlockIndex(m_program, blockName);
    if (idx != GL_INVALID_INDEX) {
        glUniformBlockBinding(m_program, idx, bindingPoint);
    }
}

GLint ShaderProgram::uniformLocation(const std::string& name) {
    if (m_program == 0) {
        return -1;
    }
    auto it = m_uniformCache.find(name);
    if (it != m_uniformCache.end()) {
        return it->second;
    }
    GLint loc = glGetUniformLocation(m_program, name.c_str());
    m_uniformCache.emplace(name, loc);
    return loc;
}

} // namespace renderlib
