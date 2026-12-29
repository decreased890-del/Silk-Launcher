#pragma once

#include "falcon/gfx/gl.hpp"

#include <string>

namespace falcon {

// Adapts desktop GLSL (330 core / compatibility / Iris shader packs) for the active GL context
// (e.g. rewriting to `#version 300 es` with explicit precision and stripping desktop ARB extensions on Android GLES3).
[[nodiscard]] std::string adaptShaderSourceForContext(const std::string& source, bool isVertex);

class ShaderProgram {
public:
    ShaderProgram() = default;
    ShaderProgram(const char* name, const char* vertexSource, const char* fragmentSource);
    ~ShaderProgram();

    ShaderProgram(const ShaderProgram&) = delete;
    ShaderProgram& operator=(const ShaderProgram&) = delete;
    ShaderProgram(ShaderProgram&& other) noexcept;
    ShaderProgram& operator=(ShaderProgram&& other) noexcept;

    void use() const;
    [[nodiscard]] gl::GLint uniform(const char* name) const;

private:
    gl::GLuint id_ = 0;
};

}  // namespace falcon
