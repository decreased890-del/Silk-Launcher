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

std::string stripUniformInitializers(const std::string& line, bool& inUniformInit, int& parenDepth) {
    // GLSL ES 3.00 forbids initializers on `uniform` declarations (Mali S0052).
    // Handles single-line, multi-declarator (`uniform float a = 0.0, b = 1.0;`),
    // nested constructors (`uniform vec3 c = vec3(1.0, 2.0, 3.0);`), and multi-line initializers.
    std::string out;
    out.reserve(line.size());
    std::size_t i = 0;
    const std::size_t n = line.size();
    while (i < n) {
        if (i + 1 < n && line[i] == '/' && line[i + 1] == '/') {
            out.append(line, i, n - i);
            break;
        }
        if (i + 1 < n && line[i] == '/' && line[i + 1] == '*') {
            const std::size_t close = line.find("*/", i + 2);
            if (close == std::string::npos) {
                out.append(line, i, n - i);
                break;
            }
            if (!inUniformInit) out.append(line, i, close + 2 - i);
            i = close + 2;
            continue;
        }
        const char c = line[i];
        if (inUniformInit) {
            if (c == '(' || c == '[' || c == '{') {
                ++parenDepth;
            } else if (c == ')' || c == ']' || c == '}') {
                if (parenDepth > 0) --parenDepth;
            } else if (parenDepth == 0 && (c == ',' || c == ';')) {
                inUniformInit = false;
                out += c;
            }
            ++i;
            continue;
        }
        if (c == '=') {
            // Trim trailing spaces before '='
            while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
            inUniformInit = true;
            parenDepth = 0;
            ++i;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

std::string rewriteUnsizedArrayConstructors(const std::string& text) {
    // Desktop GLSL 4.30 allows `vec2[](a, b, c)`, whereas GLSL ES 3.00 requires explicit size `vec2[3](a, b, c)`.
    std::string out;
    out.reserve(text.size() + 16);
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        // Look for `[](` preceded by an identifier (type name)
        if (i + 2 < n && text[i] == '[' && text[i + 1] == ']' && text[i + 2] == '(' &&
            !out.empty() && (std::isalnum(static_cast<unsigned char>(out.back())) || out.back() == '_')) {
            // Count top-level comma-separated elements inside `(...)`
            int depth = 1;
            int count = 0;
            bool hasContent = false;
            std::size_t j = i + 3;
            while (j < n && depth > 0) {
                if (j + 1 < n && text[j] == '/' && text[j + 1] == '/') {
                    while (j < n && text[j] != '\n') ++j;
                    continue;
                }
                if (j + 1 < n && text[j] == '/' && text[j + 1] == '*') {
                    const std::size_t close = text.find("*/", j + 2);
                    j = close == std::string::npos ? n : close + 2;
                    continue;
                }
                const char c = text[j];
                if (c == '(' || c == '[' || c == '{') {
                    ++depth;
                    hasContent = true;
                } else if (c == ')' || c == ']' || c == '}') {
                    --depth;
                } else if (depth == 1 && c == ',') {
                    ++count;
                } else if (depth == 1 && c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                    hasContent = true;
                }
                ++j;
            }
            if (depth == 0 && hasContent) {
                out += '[';
                out += std::to_string(count + 1);
                out += "](";
                i += 3;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

bool containsWord(const std::string& line, const char* word) {
    const std::size_t wlen = std::strlen(word);
    for (std::size_t p = line.find(word); p != std::string::npos; p = line.find(word, p + wlen)) {
        const bool leftOk = p == 0 || (!std::isalnum(static_cast<unsigned char>(line[p - 1])) && line[p - 1] != '_');
        const std::size_t after = p + wlen;
        const bool rightOk = after >= line.size() || (!std::isalnum(static_cast<unsigned char>(line[after])) && line[after] != '_');
        if (leftOk && rightOk) return true;
    }
    return false;
}

void stripWord(std::string& line, const char* word) {
    const std::size_t wlen = std::strlen(word);
    for (std::size_t p = line.find(word); p != std::string::npos; p = line.find(word, p)) {
        const bool leftOk = p == 0 || (!std::isalnum(static_cast<unsigned char>(line[p - 1])) && line[p - 1] != '_');
        const std::size_t after = p + wlen;
        const bool rightOk = after >= line.size() || (!std::isalnum(static_cast<unsigned char>(line[after])) && line[after] != '_');
        if (leftOk && rightOk) {
            line.erase(p, wlen);
        } else {
            p = after;
        }
    }
}

void stripLayoutQualifierKey(std::string& line, const char* key) {
    const std::size_t klen = std::strlen(key);
    const std::size_t lp = line.find("layout");
    if (lp == std::string::npos) return;
    const std::size_t open = line.find('(', lp);
    const std::size_t close = open != std::string::npos ? line.find(')', open) : std::string::npos;
    if (open == std::string::npos || close == std::string::npos) return;
    std::string inner = line.substr(open + 1, close - open - 1);
    const std::size_t bp = inner.find(key);
    if (bp == std::string::npos) return;
    std::size_t bEnd = bp + klen;
    while (bEnd < inner.size() && inner[bEnd] != ',') ++bEnd;
    if (bEnd < inner.size() && inner[bEnd] == ',') ++bEnd;
    std::size_t bStart = bp;
    while (bStart > 0 && (inner[bStart - 1] == ' ' || inner[bStart - 1] == '\t' || inner[bStart - 1] == ',')) --bStart;
    inner.erase(bStart, bEnd - bStart);
    while (!inner.empty() && (inner.front() == ' ' || inner.front() == '\t' || inner.front() == ',')) inner.erase(inner.begin());
    while (!inner.empty() && (inner.back() == ' ' || inner.back() == '\t' || inner.back() == ',')) inner.pop_back();
    if (inner.empty()) {
        line.erase(lp, close - lp + 1);
    } else {
        line.replace(open + 1, close - open - 1, inner);
    }
}

std::string adaptShaderPackTo300Es(const std::string& source, bool isVertex) {
    // Sanitization for strict GLSL ES 3.00 drivers (Mali, Adreno, PowerVR):
    //  - Promote `#version ...` to `#version 300 es` with full highp precision defaults
    //  - Strip desktop `#extension GL_ARB_*` / `GL_EXT_gpu_shader4` / `GL_NV_*` / `GL_AMD_*` directives
    //  - Strip `noperspective` and `precise` qualifiers (invalid in GLSL ES 3.00)
    //  - Strip `binding = N` inside layout(...) qualifiers (and `location = N` on uniform lines)
    //  - Strip `uniform` variable initializers (forbidden in GLSL ES 3.00 -> Mali S0052)
    //  - Rewrite desktop GLSL 4.30 unsized array constructors `T[](...)` -> `T[N](...)`
    std::string out;
    out.reserve(source.size() + 384);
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

    bool inUniformInit = false;
    int uniformParenDepth = 0;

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
                // Keep only GLES-valid OES/EXT extensions; drop desktop ARB/NV/ATI/AMD/INTEL/gpu_shader4 extensions
                if (line.find("GL_ARB_") != std::string::npos ||
                    line.find("GL_EXT_gpu_shader4") != std::string::npos ||
                    line.find("GL_EXT_shader_texture_lod") != std::string::npos ||
                    line.find("GL_EXT_texture_array") != std::string::npos ||
                    line.find("GL_EXT_geometry_shader4") != std::string::npos ||
                    line.find("GL_NV_") != std::string::npos ||
                    line.find("GL_ATI_") != std::string::npos ||
                    line.find("GL_AMD_") != std::string::npos ||
                    line.find("GL_INTEL_") != std::string::npos ||
                    line.find("GL_KHR_") != std::string::npos) {
                    skipLine = true;
                }
            }
        }

        if (!skipLine) {
            stripWord(line, "noperspective");
            stripWord(line, "precise");

            // Strip `binding = N` from `layout(...)` qualifiers (unsupported in GLSL ES 3.00)
            const bool isUniformDecl = containsWord(line, "uniform");
            if (line.find("layout") != std::string::npos) {
                stripLayoutQualifierKey(line, "binding");
                if (isUniformDecl) {
                    stripLayoutQualifierKey(line, "location");
                }
            }

            // Strip `uniform` variable initializers (forbidden in GLSL ES 3.00; e.g. Mali S0052)
            // Skip `#` preprocessor lines and uniform interface blocks (`uniform Foo { ... }`).
            if (inUniformInit || (isUniformDecl && (first >= line.size() || line[first] != '#') && line.find('{') == std::string::npos && line.find('=') != std::string::npos)) {
                line = stripUniformInitializers(line, inUniformInit, uniformParenDepth);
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
    return rewriteUnsizedArrayConstructors(out);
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
