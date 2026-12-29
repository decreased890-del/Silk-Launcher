#include "falcon/gfx/shader.hpp"
#include "falcon/gfx/gfx_backend.hpp"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace falcon {
namespace {

gl::GLuint compile(gl::GLenum type, const char* source, const char* name) {
    const gl::GLuint shader = gl::CreateShader(type);
    gl::ShaderSource(shader, 1, &source, nullptr);
    gl::CompileShader(shader);

    gl::GLint ok = 0;
    gl::GetShaderiv(shader, gl::COMPILE_STATUS, &ok);
    if (ok == 0) {
        gl::GLint len = 0;
        gl::GetShaderiv(shader, gl::INFO_LOG_LENGTH, &len);
        std::vector<char> log(static_cast<std::size_t>(len > 1 ? len : 1));
        gl::GetShaderInfoLog(shader, len, nullptr, log.data());
        gl::DeleteShader(shader);
        throw std::runtime_error(std::string("shader '") + name + "' failed to compile: " +
                                 log.data());
    }
    return shader;
}

struct Binding {
    gl::GLuint index;
    std::string name;
};

// The game's shaders are written for GLSL 3.30 (OpenGL 3.3). For an OpenGL 3.1 context they are rewritten here as 1.40: the version line changes
// and "layout(location = N)" goes (1.40 has no such syntax), the places it named are bound with glBindAttribLocation / glBindFragDataLocation
// before linking instead. Everything else the shaders use (in/out, texture(), integer ops, flat) is already 1.30/1.40.
std::string adaptTo140(const char* source, bool vertex, std::vector<Binding>& attribs, std::vector<Binding>& fragOuts) {
    std::string out;
    out.reserve(std::strlen(source) + 32);
    gl::GLuint nextOut = 0;
    const char* p = source;
    while (*p != '\0') {
        const char* nl = std::strchr(p, '\n');
        std::string line(p, nl != nullptr ? static_cast<std::size_t>(nl - p) : std::strlen(p));
        p = nl != nullptr ? nl + 1 : p + std::strlen(p);
        // (a line's own leading whitespace)
        const auto firstNonSpace = [&]() {
            std::size_t i = 0;
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
            return i;
        };
        const std::size_t start = firstNonSpace();
        if (line.compare(start, 8, "#version") == 0 && line.find("330") != std::string::npos) {
            line = "#version 140";
        } else if (start < line.size() && line.compare(start, 6, "layout") == 0) {
            const std::size_t open = line.find('(', start);
            const std::size_t close = open == std::string::npos ? std::string::npos : line.find(')', open);
            const std::size_t loc = line.find("location", open == std::string::npos ? 0 : open);
            const std::size_t eq = loc == std::string::npos ? std::string::npos : line.find('=', loc);
            if (close != std::string::npos && eq != std::string::npos && eq < close) {
                const gl::GLuint index = static_cast<gl::GLuint>(std::strtoul(line.c_str() + eq + 1, nullptr, 10));
                const std::size_t semi = line.find(';', close);
                if (semi != std::string::npos) {
                    std::string decl = line.substr(close + 1, semi - close - 1);
                    std::size_t b = 0;
                    while (b < decl.size() && decl[b] == ' ') ++b;
                    const std::size_t e = decl.find_last_not_of(" \t\r");
                    decl = e == std::string::npos ? std::string() : decl.substr(b, e - b + 1);
                    // The name is the last identifier of the declaration.
                    std::size_t nameEnd = decl.size();
                    while (nameEnd > 0 && !(std::isalnum(static_cast<unsigned char>(decl[nameEnd - 1])) || decl[nameEnd - 1] == '_')) --nameEnd;
                    std::size_t nameStart = nameEnd;
                    while (nameStart > 0 && (std::isalnum(static_cast<unsigned char>(decl[nameStart - 1])) || decl[nameStart - 1] == '_')) --nameStart;
                    const std::string name = decl.substr(nameStart, nameEnd - nameStart);
                    if (!name.empty()) {
                        if (decl.compare(0, 2, "in") == 0 && vertex) attribs.push_back({index, name});
                        else if (decl.compare(0, 3, "out") == 0 && !vertex) fragOuts.push_back({index, name});
                    }
                    line = line.substr(0, start) + decl + ";" + line.substr(semi + 1);
                }
            }
        } else if (!vertex && line.compare(start, 3, "out") == 0 && start + 3 < line.size() && line[start + 3] == ' ') {
            // A fragment output with no location: one per picture can be bound to 0 (and each after it in order).
            const std::size_t semi = line.find(';', start);
            if (semi != std::string::npos) {
                std::string decl = line.substr(start + 3, semi - start - 3);
                while (!decl.empty() && decl.front() == ' ') decl.erase(decl.begin());
                std::size_t nameEnd = decl.size();
                while (nameEnd > 0 && !(std::isalnum(static_cast<unsigned char>(decl[nameEnd - 1])) || decl[nameEnd - 1] == '_')) --nameEnd;
                std::size_t nameStart = nameEnd;
                while (nameStart > 0 && (std::isalnum(static_cast<unsigned char>(decl[nameStart - 1])) || decl[nameStart - 1] == '_')) --nameStart;
                const std::string name = decl.substr(nameStart, nameEnd - nameStart);
                if (!name.empty()) fragOuts.push_back({nextOut++, name});
            }
        }
        out += line;
        if (nl != nullptr) out += '\n';
    }
    return out;
}

// Translates desktop GLSL 330 core shaders to OpenGL ES 3.00 (`#version 300 es`) for Android.
// GLSL ES 3.00 requires `#version 300 es` to be the very first line (no preceding comments)
// and requires explicit default precision qualifiers for floats, ints, and sampler types.
std::string adaptTo300Es(const char* source) {
    std::string out;
    out.reserve(std::strlen(source) + 256);
    out += "#version 300 es\n";
    out += "precision highp float;\n";
    out += "precision highp int;\n";
    out += "precision highp sampler2D;\n";
    out += "precision highp sampler2DArray;\n";
    out += "precision highp sampler3D;\n";
    out += "precision highp samplerCube;\n";
    out += "precision highp sampler2DShadow;\n";

    const char* p = source;
    bool strippedVersion = false;
    while (*p != '\0') {
        const char* nl = std::strchr(p, '\n');
        std::string line(p, nl != nullptr ? static_cast<std::size_t>(nl - p) : std::strlen(p));
        p = nl != nullptr ? nl + 1 : p + std::strlen(p);

        std::size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t' || line[start] == '\r')) ++start;
        if (!strippedVersion && line.compare(start, 8, "#version") == 0) {
            strippedVersion = true;
            continue;
        }
        // Strip leading single-line comments before #version (e.g., "// vk: gui.vert") cleanly.
        if (!strippedVersion && line.compare(start, 2, "//") == 0) {
            continue;
        }
        out += line;
        if (nl != nullptr) out += '\n';
    }
    return out;
}

std::string adaptShaderPackTo300Es(const std::string& source, bool isVertex) {
    // Line-by-line sanitization for GLSL ES 3.00:
    //  - Promote `#version ...` to `#version 300 es` with full highp precision defaults
    //  - Strip desktop `#extension GL_ARB_*` / `GL_EXT_gpu_shader4` / `GL_NV_*` directives
    //  - Strip `noperspective` qualifier (invalid in GLSL ES 3.00)
    //  - Strip `binding = N` inside layout(...) qualifiers (GLSL ES 3.00 lacks explicit uniform bindings; uniforms are set via glUniform1i)
    std::string out;
    out.reserve(source.size() + 320);
    out += "#version 300 es\n"
           "precision highp float;\n"
           "precision highp int;\n"
           "precision highp sampler2D;\n"
           "precision highp sampler2DArray;\n"
           "precision highp sampler3D;\n"
           "precision highp samplerCube;\n"
           "precision highp sampler2DShadow;\n"
           "precision highp isampler2D;\n"
           "precision highp usampler2D;\n";

    std::size_t pos = 0;
    while (pos < source.size()) {
        const std::size_t end = source.find('\n', pos);
        const std::size_t lineEnd = end == std::string::npos ? source.size() : end;
        std::string line = source.substr(pos, lineEnd - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        // Find first non-whitespace
        std::size_t first = 0;
        while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) ++first;

        bool skipLine = false;
        if (first < line.size() && line[first] == '#') {
            std::size_t d = first + 1;
            while (d < line.size() && (line[d] == ' ' || line[d] == '\t')) ++d;
            if (line.compare(d, 7, "version") == 0) {
                skipLine = true;
            } else if (line.compare(d, 9, "extension") == 0) {
                // Keep only GLES-valid OES/EXT extensions; drop desktop ARB/NV/ATI/gpu_shader4 extensions
                if (line.find("GL_ARB_") != std::string::npos ||
                    line.find("GL_EXT_gpu_shader4") != std::string::npos ||
                    line.find("GL_EXT_shader_texture_lod") != std::string::npos ||
                    line.find("GL_NV_") != std::string::npos ||
                    line.find("GL_ATI_") != std::string::npos ||
                    line.find("GL_KHR_") != std::string::npos) {
                    skipLine = true;
                }
            }
        }

        if (!skipLine) {
            // Strip `noperspective` qualifier (not in GLSL ES 3.00)
            for (std::size_t np = line.find("noperspective"); np != std::string::npos; np = line.find("noperspective", np)) {
                const bool leftOk = np == 0 || (!std::isalnum(static_cast<unsigned char>(line[np - 1])) && line[np - 1] != '_');
                const std::size_t after = np + 13;
                const bool rightOk = after >= line.size() || (!std::isalnum(static_cast<unsigned char>(line[after])) && line[after] != '_');
                if (leftOk && rightOk) {
                    line.erase(np, 13);
                } else {
                    np = after;
                }
            }

            // Strip `binding = N` from `layout(...)` qualifiers (unsupported in GLSL ES 3.00)
            if (line.find("layout") != std::string::npos && line.find("binding") != std::string::npos) {
                const std::size_t lp = line.find("layout");
                const std::size_t open = line.find('(', lp);
                const std::size_t close = open != std::string::npos ? line.find(')', open) : std::string::npos;
                if (open != std::string::npos && close != std::string::npos) {
                    std::string inner = line.substr(open + 1, close - open - 1);
                    const std::size_t bp = inner.find("binding");
                    if (bp != std::string::npos) {
                        std::size_t bEnd = bp + 7;
                        while (bEnd < inner.size() && inner[bEnd] != ',') ++bEnd;
                        if (bEnd < inner.size() && inner[bEnd] == ',') ++bEnd;
                        std::size_t bStart = bp;
                        while (bStart > 0 && (inner[bStart - 1] == ' ' || inner[bStart - 1] == '\t' || inner[bStart - 1] == ',')) --bStart;
                        inner.erase(bStart, bEnd - bStart);
                        // Trim whitespace/commas
                        while (!inner.empty() && (inner.front() == ' ' || inner.front() == '\t' || inner.front() == ',')) inner.erase(inner.begin());
                        while (!inner.empty() && (inner.back() == ' ' || inner.back() == '\t' || inner.back() == ',')) inner.pop_back();
                        if (inner.empty()) {
                            line.erase(lp, close - lp + 1);
                        } else {
                            line.replace(open + 1, close - open - 1, inner);
                        }
                    }
                }
            }

            // Replace desktop `gl_ClipDistance` assignments in vertex shaders if present
            if (isVertex && line.find("gl_ClipDistance") != std::string::npos) {
                out += "// stripped gl_ClipDistance for GLES3\n";
                pos = end == std::string::npos ? source.size() : end + 1;
                continue;
            }

            out += line;
            out += '\n';
        }

        pos = end == std::string::npos ? source.size() : end + 1;
    }
    return out;
}

}  // namespace

std::string adaptShaderSourceForContext(const std::string& source, bool isVertex) {
    const GraphicsApi activeApi = gfxActiveApi();
    const bool isOpenGl = (activeApi == GraphicsApi::OpenGL || activeApi == GraphicsApi::OpenGL31);
    if (gl::glslVersion() == 300 && isOpenGl) {
        return adaptShaderPackTo300Es(source, isVertex);
    }
    return source;
}

ShaderProgram::ShaderProgram(const char* name, const char* vertexSource,
                             const char* fragmentSource) {
    std::string vertexAdapted, fragmentAdapted;
    std::vector<Binding> attribs, fragOuts, unused;
    const GraphicsApi activeApi = gfxActiveApi();
    const bool isOpenGl = (activeApi == GraphicsApi::OpenGL || activeApi == GraphicsApi::OpenGL31);
    const int ver = gl::glslVersion();
    if (ver == 300 && isOpenGl) {
        vertexAdapted = adaptTo300Es(vertexSource);
        fragmentAdapted = adaptTo300Es(fragmentSource);
        vertexSource = vertexAdapted.c_str();
        fragmentSource = fragmentAdapted.c_str();
    } else if (ver < 330 && isOpenGl) {
        vertexAdapted = adaptTo140(vertexSource, true, attribs, unused);
        fragmentAdapted = adaptTo140(fragmentSource, false, unused, fragOuts);
        vertexSource = vertexAdapted.c_str();
        fragmentSource = fragmentAdapted.c_str();
    }
    const gl::GLuint vs = compile(gl::VERTEX_SHADER, vertexSource, name);
    const gl::GLuint fs = compile(gl::FRAGMENT_SHADER, fragmentSource, name);

    id_ = gl::CreateProgram();
    for (const Binding& b : attribs) gl::BindAttribLocation(id_, b.index, b.name.c_str());
    for (const Binding& b : fragOuts) gl::BindFragDataLocation(id_, b.index, b.name.c_str());
    gl::AttachShader(id_, vs);
    gl::AttachShader(id_, fs);
    gl::LinkProgram(id_);
    gl::DeleteShader(vs);
    gl::DeleteShader(fs);

    gl::GLint ok = 0;
    gl::GetProgramiv(id_, gl::LINK_STATUS, &ok);
    if (ok == 0) {
        gl::GLint len = 0;
        gl::GetProgramiv(id_, gl::INFO_LOG_LENGTH, &len);
        std::vector<char> log(static_cast<std::size_t>(len > 1 ? len : 1));
        gl::GetProgramInfoLog(id_, len, nullptr, log.data());
        gl::DeleteProgram(id_);
        id_ = 0;
        throw std::runtime_error(std::string("shader '") + name + "' failed to link: " +
                                 log.data());
    }
}

ShaderProgram::~ShaderProgram() {
    if (id_ != 0) gl::DeleteProgram(id_);
}

ShaderProgram::ShaderProgram(ShaderProgram&& other) noexcept : id_(std::exchange(other.id_, 0)) {}

ShaderProgram& ShaderProgram::operator=(ShaderProgram&& other) noexcept {
    if (this != &other) {
        if (id_ != 0) gl::DeleteProgram(id_);
        id_ = std::exchange(other.id_, 0);
    }
    return *this;
}

void ShaderProgram::use() const { gl::UseProgram(id_); }

gl::GLint ShaderProgram::uniform(const char* name) const {
    return gl::GetUniformLocation(id_, name);
}

}  // namespace falcon
