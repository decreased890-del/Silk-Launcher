#include "falcon/gfx/shader.hpp"
#include "falcon/gfx/gfx_backend.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_set>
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
        if (i + 1 < n && text[i] == '/' && text[i + 1] == '/') {
            while (i < n && text[i] != '\n') out += text[i++];
            continue;
        }
        if (i + 1 < n && text[i] == '/' && text[i + 1] == '*') {
            const std::size_t close = text.find("*/", i + 2);
            const std::size_t stop = close == std::string::npos ? n : close + 2;
            out.append(text, i, stop - i);
            i = stop;
            continue;
        }
        // Look for `[](` (allowing optional whitespace between `]` and `(`) preceded by an identifier (type name)
        std::size_t parenAt = std::string::npos;
        if (i + 2 < n && text[i] == '[' && text[i + 1] == ']' &&
            !out.empty() && (std::isalnum(static_cast<unsigned char>(out.back())) || out.back() == '_')) {
            std::size_t ws = i + 2;
            while (ws < n && (text[ws] == ' ' || text[ws] == '\t' || text[ws] == '\r' || text[ws] == '\n')) ++ws;
            if (ws < n && text[ws] == '(') parenAt = ws;
        }
        if (parenAt != std::string::npos) {
            // Count top-level comma-separated elements inside `(...)`
            int depth = 1;
            int count = 0;
            bool hasContent = false;
            std::size_t j = parenAt + 1;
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
                i = parenAt + 1;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

bool isGlslIdentStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isGlslIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isGlslBuiltinType(const std::string& name) {
    static const char* const kTypes[] = {
        "float", "int", "uint", "bool",
        "vec2", "vec3", "vec4",
        "ivec2", "ivec3", "ivec4",
        "uvec2", "uvec3", "uvec4",
        "bvec2", "bvec3", "bvec4",
        "mat2", "mat3", "mat4",
        "mat2x2", "mat2x3", "mat2x4",
        "mat3x2", "mat3x3", "mat3x4",
        "mat4x2", "mat4x3", "mat4x4",
    };
    for (const char* t : kTypes) {
        if (name == t) return true;
    }
    return false;
}

std::string trimGlsl(const std::string& s) {
    const std::size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const std::size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

struct GlslToken {
    enum Kind { Ident, Number, Punct };
    Kind kind;
    std::string text;
    std::size_t start;
    std::size_t end;
};

std::vector<GlslToken> tokenizeGlsl(const std::string& s) {
    std::vector<GlslToken> tokens;
    std::size_t i = 0;
    const std::size_t n = s.size();
    while (i < n) {
        const char c = s[i];
        if (std::isspace(static_cast<unsigned char>(c)) != 0) {
            ++i;
            continue;
        }
        if (i + 1 < n && c == '/' && s[i + 1] == '/') {
            while (i < n && s[i] != '\n') ++i;
            continue;
        }
        if (i + 1 < n && c == '/' && s[i + 1] == '*') {
            const std::size_t close = s.find("*/", i + 2);
            i = close == std::string::npos ? n : close + 2;
            continue;
        }
        if (isGlslIdentStart(c)) {
            const std::size_t start = i;
            while (i < n && isGlslIdentChar(s[i])) ++i;
            tokens.push_back({GlslToken::Ident, s.substr(start, i - start), start, i});
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) != 0 || (c == '.' && i + 1 < n && std::isdigit(static_cast<unsigned char>(s[i + 1])) != 0)) {
            const std::size_t start = i;
            if (c == '0' && i + 1 < n && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
                i += 2;
                while (i < n && std::isxdigit(static_cast<unsigned char>(s[i])) != 0) ++i;
            } else {
                while (i < n && (std::isdigit(static_cast<unsigned char>(s[i])) != 0 || s[i] == '.')) ++i;
                if (i < n && (s[i] == 'e' || s[i] == 'E')) {
                    ++i;
                    if (i < n && (s[i] == '+' || s[i] == '-')) ++i;
                    while (i < n && std::isdigit(static_cast<unsigned char>(s[i])) != 0) ++i;
                }
            }
            while (i < n && (s[i] == 'u' || s[i] == 'U' || s[i] == 'f' || s[i] == 'F' || s[i] == 'l' || s[i] == 'L')) ++i;
            tokens.push_back({GlslToken::Number, s.substr(start, i - start), start, i});
            continue;
        }
        tokens.push_back({GlslToken::Punct, std::string(1, c), i, i + 1});
        ++i;
    }
    return tokens;
}

bool isGles3ConstantExpr(const std::string& expr, const std::vector<std::string>& constNames,
                         const std::vector<std::string>& structTypes) {
    const auto isKnown = [](const std::vector<std::string>& list, const std::string& name) {
        for (const std::string& item : list) {
            if (item == name) return true;
        }
        return false;
    };
    const std::vector<GlslToken> toks = tokenizeGlsl(expr);
    if (toks.empty()) return false;
    for (std::size_t i = 0; i < toks.size(); ++i) {
        const GlslToken& t = toks[i];
        if (t.kind != GlslToken::Ident) continue;
        // Swizzle / struct member access (e.g. `.xyz`, `.r`)
        if (i > 0 && toks[i - 1].kind == GlslToken::Punct && toks[i - 1].text == ".") continue;
        if (t.text == "true" || t.text == "false") continue;
        const bool isType = isGlslBuiltinType(t.text) || isKnown(structTypes, t.text);
        const bool followedByParen = i + 1 < toks.size() && toks[i + 1].kind == GlslToken::Punct && toks[i + 1].text == "(";
        bool followedByArrayCtor = false;
        if (isType && i + 1 < toks.size() && toks[i + 1].kind == GlslToken::Punct && toks[i + 1].text == "[") {
            int depth = 1;
            std::size_t j = i + 2;
            while (j < toks.size() && depth > 0) {
                if (toks[j].kind == GlslToken::Punct && toks[j].text == "[") ++depth;
                else if (toks[j].kind == GlslToken::Punct && toks[j].text == "]") --depth;
                ++j;
            }
            if (depth == 0 && j < toks.size() && toks[j].kind == GlslToken::Punct && toks[j].text == "(") {
                followedByArrayCtor = true;
            }
        }
        if (followedByParen || followedByArrayCtor) {
            // In GLSL ES 3.00 strict drivers (Mali), only type/array constructors are guaranteed
            // constant expressions; built-in math functions (sin, pow, radians, normalize...) fail S0012.
            if (!isType) return false;
            continue;
        }
        if (!isKnown(constNames, t.text)) return false;
    }
    return true;
}

std::string hoistNonConstGlobalInitializers(const std::string& text) {
    // GLSL ES 3.00 (notably Mali S0012) requires every global variable initializer — even non-const ones
    // like `vec2 view = vec2(viewWidth, viewHeight);` or `const float k = pow(2.0, 2.2);` — to be a pure
    // constant expression. Move any non-constant global initializers to the very top of `void main()`.
    std::string out;
    out.reserve(text.size() + 256);
    std::string mainInits;
    std::vector<std::string> constNames;
    std::vector<std::string> structTypes;
    std::size_t lastMainOpenBrace = std::string::npos;

    const auto containsStr = [](const std::vector<std::string>& list, const std::string& v) {
        for (const std::string& s : list) {
            if (s == v) return true;
        }
        return false;
    };
    const auto isSkipQualifier = [](const std::string& w) {
        return w == "uniform" || w == "in" || w == "out" || w == "attribute" || w == "varying" ||
               w == "buffer" || w == "shared" || w == "precision" || w == "subroutine" ||
               w == "struct" || w == "layout";
    };
    const auto isVarQualifier = [](const std::string& w) {
        return w == "const" || w == "highp" || w == "mediump" || w == "lowp" ||
               w == "flat" || w == "smooth" || w == "centroid" || w == "invariant";
    };

    const auto skipBalanced = [&](std::size_t pos, char openC, char closeC) -> std::size_t {
        int depth = 0;
        const std::size_t n = text.size();
        while (pos < n) {
            if (pos + 1 < n && text[pos] == '/' && text[pos + 1] == '/') {
                while (pos < n && text[pos] != '\n') ++pos;
                continue;
            }
            if (pos + 1 < n && text[pos] == '/' && text[pos + 1] == '*') {
                const std::size_t close = text.find("*/", pos + 2);
                pos = close == std::string::npos ? n : close + 2;
                continue;
            }
            if (text[pos] == openC) ++depth;
            else if (text[pos] == closeC) {
                --depth;
                if (depth == 0) return pos + 1;
            }
            ++pos;
        }
        return n;
    };

    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        const char c = text[i];
        if (std::isspace(static_cast<unsigned char>(c)) != 0) {
            out += c;
            ++i;
            continue;
        }
        if (i + 1 < n && c == '/' && text[i + 1] == '/') {
            while (i < n && text[i] != '\n') out += text[i++];
            continue;
        }
        if (i + 1 < n && c == '/' && text[i + 1] == '*') {
            const std::size_t close = text.find("*/", i + 2);
            const std::size_t stop = close == std::string::npos ? n : close + 2;
            out.append(text, i, stop - i);
            i = stop;
            continue;
        }
        if (c == '#') {
            while (i < n) {
                if (text[i] == '\\' && i + 1 < n && text[i + 1] == '\n') {
                    out += "\\\n";
                    i += 2;
                    continue;
                }
                if (text[i] == '\\' && i + 2 < n && text[i + 1] == '\r' && text[i + 2] == '\n') {
                    out += "\\\r\n";
                    i += 3;
                    continue;
                }
                out += text[i];
                if (text[i] == '\n') {
                    ++i;
                    break;
                }
                ++i;
            }
            continue;
        }

        // Top-level declaration or function definition: scan to `;` or `{` at depth 0.
        // Track braceDepth after `=` so array brace-initializers (`const T a[] = { ... };`) scan to `;`.
        const std::size_t start = i;
        int parenDepth = 0, bracketDepth = 0, braceDepth = 0;
        bool seenEq = false;
        std::size_t pos = i;
        char term = '\0';
        while (pos < n) {
            if (pos + 1 < n && text[pos] == '/' && text[pos + 1] == '/') {
                while (pos < n && text[pos] != '\n') ++pos;
                continue;
            }
            if (pos + 1 < n && text[pos] == '/' && text[pos + 1] == '*') {
                const std::size_t close = text.find("*/", pos + 2);
                pos = close == std::string::npos ? n : close + 2;
                continue;
            }
            if (text[pos] == '#') {
                while (pos < n && text[pos] != '\n') ++pos;
                continue;
            }
            const char ch = text[pos];
            if (ch == '(') ++parenDepth;
            else if (ch == ')' && parenDepth > 0) --parenDepth;
            else if (ch == '[') ++bracketDepth;
            else if (ch == ']' && bracketDepth > 0) --bracketDepth;
            else if (ch == '=' && parenDepth == 0 && bracketDepth == 0 && braceDepth == 0) seenEq = true;
            else if (seenEq && ch == '{') ++braceDepth;
            else if (seenEq && ch == '}' && braceDepth > 0) --braceDepth;
            else if (parenDepth == 0 && bracketDepth == 0 && braceDepth == 0 && (ch == ';' || ch == '{')) {
                term = ch;
                break;
            }
            ++pos;
        }

        if (term == '{') {
            const std::string header = text.substr(start, pos - start);
            const std::vector<GlslToken> htoks = tokenizeGlsl(header);
            // Record struct type names so struct constructors can be recognized.
            if (!htoks.empty() && htoks[0].kind == GlslToken::Ident && htoks[0].text == "struct" &&
                htoks.size() >= 2 && htoks[1].kind == GlslToken::Ident) {
                if (!containsStr(structTypes, htoks[1].text)) structTypes.push_back(htoks[1].text);
            }
            const std::size_t afterBrace = skipBalanced(pos, '{', '}');
            // Detect `void main(...) { ... }` definition.
            bool isMainDef = false;
            if (htoks.size() >= 4 && htoks[0].kind == GlslToken::Ident && htoks[0].text == "void" &&
                htoks[1].kind == GlslToken::Ident && htoks[1].text == "main" &&
                htoks[2].kind == GlslToken::Punct && htoks[2].text == "(") {
                isMainDef = true;
            }
            out.append(text, start, pos - start);
            const std::size_t openOut = out.size();
            out.append(text, pos, afterBrace - pos);
            if (isMainDef) lastMainOpenBrace = openOut;
            i = afterBrace;
            continue;
        }

        if (term == ';') {
            const std::string stmt = text.substr(start, pos - start);
            const std::vector<GlslToken> toks = tokenizeGlsl(stmt);
            bool skip = toks.empty();
            bool isConst = false;
            bool hasTopEq = false;
            bool hasParenBeforeEq = false;
            int d = 0;
            for (const GlslToken& t : toks) {
                if (t.kind == GlslToken::Punct) {
                    if (t.text == "(" || t.text == "[") ++d;
                    else if ((t.text == ")" || t.text == "]") && d > 0) --d;
                    else if (d == 0 && t.text == "=") hasTopEq = true;
                    if (t.text == "(" && !hasTopEq) hasParenBeforeEq = true;
                } else if (t.kind == GlslToken::Ident && d == 0 && !hasTopEq) {
                    if (isSkipQualifier(t.text)) {
                        skip = true;
                        break;
                    }
                    if (t.text == "const") isConst = true;
                }
            }
            if (skip || !hasTopEq || hasParenBeforeEq) {
                out.append(text, start, pos + 1 - start);
                i = pos + 1;
                continue;
            }

            // Parse qualifiers and type name.
            std::size_t ti = 0;
            std::string qualsKeep, qualsNoConst;
            while (ti < toks.size() && toks[ti].kind == GlslToken::Ident && isVarQualifier(toks[ti].text)) {
                qualsKeep += toks[ti].text + " ";
                if (toks[ti].text != "const") qualsNoConst += toks[ti].text + " ";
                ++ti;
            }
            if (ti >= toks.size() || toks[ti].kind != GlslToken::Ident) {
                out.append(text, start, pos + 1 - start);
                i = pos + 1;
                continue;
            }
            const std::string typeName = toks[ti].text;
            const std::size_t typeEnd = toks[ti].end;
            ++ti;
            std::string typeArray;
            if (ti < toks.size() && toks[ti].kind == GlslToken::Punct && toks[ti].text == "[") {
                const std::size_t arrStart = toks[ti].start;
                int bd = 1;
                ++ti;
                while (ti < toks.size() && bd > 0) {
                    if (toks[ti].kind == GlslToken::Punct && toks[ti].text == "[") ++bd;
                    else if (toks[ti].kind == GlslToken::Punct && toks[ti].text == "]") --bd;
                    ++ti;
                }
                if (bd != 0) {
                    out.append(text, start, pos + 1 - start);
                    i = pos + 1;
                    continue;
                }
                typeArray = trimGlsl(stmt.substr(arrStart, toks[ti - 1].end - arrStart));
            }
            (void)typeEnd;

            struct Decl {
                std::string name;
                std::string arraySuffix;
                bool hasInit = false;
                std::string initExpr;
                bool initIsConst = false;
            };
            std::vector<Decl> decls;
            bool parseOk = true;
            while (ti < toks.size()) {
                if (toks[ti].kind != GlslToken::Ident) {
                    parseOk = false;
                    break;
                }
                Decl decl;
                decl.name = toks[ti].text;
                ++ti;
                while (ti < toks.size() && toks[ti].kind == GlslToken::Punct && toks[ti].text == "[") {
                    const std::size_t aStart = toks[ti].start;
                    int bd = 1;
                    ++ti;
                    while (ti < toks.size() && bd > 0) {
                        if (toks[ti].kind == GlslToken::Punct && toks[ti].text == "[") ++bd;
                        else if (toks[ti].kind == GlslToken::Punct && toks[ti].text == "]") --bd;
                        ++ti;
                    }
                    if (bd != 0) {
                        parseOk = false;
                        break;
                    }
                    decl.arraySuffix += trimGlsl(stmt.substr(aStart, toks[ti - 1].end - aStart));
                }
                if (!parseOk) break;
                if (ti < toks.size() && toks[ti].kind == GlslToken::Punct && toks[ti].text == "=") {
                    decl.hasInit = true;
                    ++ti;
                    if (ti >= toks.size()) {
                        parseOk = false;
                        break;
                    }
                    const std::size_t exprStart = toks[ti].start;
                    int ed = 0;
                    while (ti < toks.size()) {
                        if (toks[ti].kind == GlslToken::Punct) {
                            if (toks[ti].text == "(" || toks[ti].text == "[" || toks[ti].text == "{") ++ed;
                            else if ((toks[ti].text == ")" || toks[ti].text == "]" || toks[ti].text == "}") && ed > 0) --ed;
                            else if (ed == 0 && toks[ti].text == ",") break;
                        }
                        ++ti;
                    }
                    decl.initExpr = trimGlsl(stmt.substr(exprStart, toks[ti - 1].end - exprStart));
                    decl.initIsConst = isGles3ConstantExpr(decl.initExpr, constNames, structTypes);
                    // Strict GLSL ES 3.00 drivers (Mali S0012) can reject array constructors at global scope even when const.
                    // Hoist 1D/N-D array initializers to the top of void main() element-wise where portable.
                    if (!typeArray.empty() || !decl.arraySuffix.empty()) {
                        decl.initIsConst = false;
                    }
                }
                decls.push_back(std::move(decl));
                if (ti < toks.size()) {
                    if (toks[ti].kind == GlslToken::Punct && toks[ti].text == ",") {
                        ++ti;
                        continue;
                    }
                    parseOk = false;
                    break;
                }
            }

            if (!parseOk || decls.empty()) {
                out.append(text, start, pos + 1 - start);
                i = pos + 1;
                continue;
            }

            bool anyHoisted = false;
            for (const Decl& decl : decls) {
                if (decl.hasInit && !decl.initIsConst) anyHoisted = true;
            }
            if (!anyHoisted) {
                if (isConst) {
                    for (const Decl& decl : decls) {
                        if (decl.hasInit && !containsStr(constNames, decl.name)) constNames.push_back(decl.name);
                    }
                }
                out.append(text, start, pos + 1 - start);
                i = pos + 1;
                continue;
            }

            for (const Decl& decl : decls) {
                if (decl.hasInit && decl.initIsConst) {
                    out += qualsKeep + typeName + typeArray + " " + decl.name + decl.arraySuffix + " = " + decl.initExpr + ";\n";
                    if (isConst && !containsStr(constNames, decl.name)) constNames.push_back(decl.name);
                } else if (!decl.hasInit) {
                    out += qualsNoConst + typeName + typeArray + " " + decl.name + decl.arraySuffix + ";\n";
                } else {
                    std::string suffix = decl.arraySuffix;
                    // For array constructors (`T[N](e0, e1, ...)`), emit element-wise assignments for maximum ES 3.00 portability.
                    bool splitArray = false;
                    std::vector<std::string> elems;
                    std::string ctorSize;
                    if (!typeArray.empty() || !suffix.empty()) {
                        const std::string dims = typeArray + suffix;
                        const bool isOneDim = std::count(dims.begin(), dims.end(), '[') == 1;
                        const std::vector<GlslToken> et = tokenizeGlsl(decl.initExpr);
                        if (isOneDim && et.size() >= 5 && et[0].kind == GlslToken::Ident && et[0].text == typeName &&
                            et[1].kind == GlslToken::Punct && et[1].text == "[") {
                            std::size_t k = 2;
                            int bd = 1;
                            const std::size_t sStart = et[1].start;
                            while (k < et.size() && bd > 0) {
                                if (et[k].kind == GlslToken::Punct && et[k].text == "[") ++bd;
                                else if (et[k].kind == GlslToken::Punct && et[k].text == "]") --bd;
                                ++k;
                            }
                            if (bd == 0 && k < et.size() && et[k].kind == GlslToken::Punct && et[k].text == "(") {
                                ctorSize = trimGlsl(decl.initExpr.substr(sStart, et[k - 1].end - sStart));
                                std::size_t eStart = et[k].end;
                                int pd = 1;
                                ++k;
                                while (k < et.size() && pd > 0) {
                                    if (et[k].kind == GlslToken::Punct) {
                                        if (et[k].text == "(" || et[k].text == "[" || et[k].text == "{") ++pd;
                                        else if (et[k].text == ")" || et[k].text == "]" || et[k].text == "}") {
                                            --pd;
                                            if (pd == 0) {
                                                const std::string item = trimGlsl(decl.initExpr.substr(eStart, et[k].start - eStart));
                                                if (!item.empty()) elems.push_back(item);
                                                ++k;
                                                break;
                                            }
                                        } else if (pd == 1 && et[k].text == ",") {
                                            elems.push_back(trimGlsl(decl.initExpr.substr(eStart, et[k].start - eStart)));
                                            eStart = et[k].end;
                                        }
                                    }
                                    ++k;
                                }
                                if (pd == 0 && k == et.size() && !elems.empty()) splitArray = true;
                            }
                        } else if (isOneDim && et.size() >= 3 && et[0].kind == GlslToken::Punct && et[0].text == "{") {
                            std::size_t k = 1;
                            std::size_t eStart = et[0].end;
                            int bd = 1;
                            while (k < et.size() && bd > 0) {
                                if (et[k].kind == GlslToken::Punct) {
                                    if (et[k].text == "(" || et[k].text == "[" || et[k].text == "{") ++bd;
                                    else if (et[k].text == ")" || et[k].text == "]" || et[k].text == "}") {
                                        --bd;
                                        if (bd == 0) {
                                            const std::string item = trimGlsl(decl.initExpr.substr(eStart, et[k].start - eStart));
                                            if (!item.empty()) elems.push_back(item);
                                            ++k;
                                            break;
                                        }
                                    } else if (bd == 1 && et[k].text == ",") {
                                        const std::string item = trimGlsl(decl.initExpr.substr(eStart, et[k].start - eStart));
                                        if (!item.empty()) elems.push_back(item);
                                        eStart = et[k].end;
                                    }
                                }
                                ++k;
                            }
                            if (bd == 0 && k == et.size() && !elems.empty()) {
                                ctorSize = "[" + std::to_string(elems.size()) + "]";
                                splitArray = true;
                            }
                        }
                    }
                    std::string outTypeArray = typeArray;
                    if (suffix == "[]" && !ctorSize.empty()) suffix = ctorSize;
                    else if (outTypeArray == "[]" && !ctorSize.empty()) outTypeArray = ctorSize;
                    // Also handle trailing comma inside `T[N](...,)` or `T[]` declared without space before `name`
                    out += qualsNoConst + typeName + outTypeArray + " " + decl.name + suffix + ";\n";
                    if (splitArray) {
                        for (std::size_t idx = 0; idx < elems.size(); ++idx) {
                            mainInits += "    " + decl.name + "[" + std::to_string(idx) + "] = " + elems[idx] + ";\n";
                        }
                    } else {
                        mainInits += "    " + decl.name + " = " + decl.initExpr + ";\n";
                    }
                }
            }
            i = pos + 1;
            continue;
        }

        out.append(text, start, n - start);
        break;
    }

    if (!mainInits.empty() && lastMainOpenBrace != std::string::npos) {
        out.insert(lastMainOpenBrace + 1, "\n" + mainInits);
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
           "precision highp sampler2DArrayShadow;\n"
           "precision highp samplerCubeShadow;\n"
           "precision highp isampler2D;\n"
           "precision highp usampler2D;\n"
           "precision highp isampler3D;\n"
           "precision highp usampler3D;\n";
    // Mali strictly forbids overloading built-in `mod` (S0054), and GLSL ES 3.00/3.20 lacks `fma` (L0002).
    // Define non-conflicting `silk_mod` and `silk_fma` helpers and rewrite call sites below.
    static constexpr const char* kMathShims =
        "float silk_mod(float a, float b) { return a - b * floor(a / b); }\n"
        "float silk_mod(float a, int b) { return silk_mod(a, float(b)); }\n"
        "float silk_mod(int a, float b) { return silk_mod(float(a), b); }\n"
        "float silk_mod(int a, int b) { return silk_mod(float(a), float(b)); }\n"
        "vec2 silk_mod(vec2 a, vec2 b) { return a - b * floor(a / b); }\n"
        "vec2 silk_mod(vec2 a, float b) { return a - b * floor(a / b); }\n"
        "vec2 silk_mod(vec2 a, int b) { return silk_mod(a, float(b)); }\n"
        "vec2 silk_mod(ivec2 a, float b) { return silk_mod(vec2(a), b); }\n"
        "vec2 silk_mod(ivec2 a, int b) { return silk_mod(vec2(a), float(b)); }\n"
        "vec2 silk_mod(ivec2 a, ivec2 b) { return silk_mod(vec2(a), vec2(b)); }\n"
        "vec3 silk_mod(vec3 a, vec3 b) { return a - b * floor(a / b); }\n"
        "vec3 silk_mod(vec3 a, float b) { return a - b * floor(a / b); }\n"
        "vec3 silk_mod(vec3 a, int b) { return silk_mod(a, float(b)); }\n"
        "vec3 silk_mod(ivec3 a, float b) { return silk_mod(vec3(a), b); }\n"
        "vec3 silk_mod(ivec3 a, int b) { return silk_mod(vec3(a), float(b)); }\n"
        "vec3 silk_mod(ivec3 a, ivec3 b) { return silk_mod(vec3(a), vec3(b)); }\n"
        "vec4 silk_mod(vec4 a, vec4 b) { return a - b * floor(a / b); }\n"
        "vec4 silk_mod(vec4 a, float b) { return a - b * floor(a / b); }\n"
        "vec4 silk_mod(vec4 a, int b) { return silk_mod(a, float(b)); }\n"
        "vec4 silk_mod(ivec4 a, float b) { return silk_mod(vec4(a), b); }\n"
        "vec4 silk_mod(ivec4 a, int b) { return silk_mod(vec4(a), float(b)); }\n"
        "vec4 silk_mod(ivec4 a, ivec4 b) { return silk_mod(vec4(a), vec4(b)); }\n"
        "float silk_fma(float a, float b, float c) { return a * b + c; }\n"
        "vec2 silk_fma(vec2 a, vec2 b, vec2 c) { return a * b + c; }\n"
        "vec2 silk_fma(vec2 a, float b, vec2 c) { return a * b + c; }\n"
        "vec2 silk_fma(float a, vec2 b, vec2 c) { return a * b + c; }\n"
        "vec3 silk_fma(vec3 a, vec3 b, vec3 c) { return a * b + c; }\n"
        "vec3 silk_fma(vec3 a, float b, vec3 c) { return a * b + c; }\n"
        "vec3 silk_fma(float a, vec3 b, vec3 c) { return a * b + c; }\n"
        "vec4 silk_fma(vec4 a, vec4 b, vec4 c) { return a * b + c; }\n"
        "vec4 silk_fma(vec4 a, float b, vec4 c) { return a * b + c; }\n"
        "vec4 silk_fma(float a, vec4 b, vec4 c) { return a * b + c; }\n";
    bool mathShimsEmitted = false;
    bool inBlockComment = false;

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
            // Emit silk_mod()/silk_fma() helpers right before the first real code line (outside comments/#directives).
            if (!mathShimsEmitted && !inBlockComment && first < line.size() && line[first] != '#' &&
                !(first + 1 < line.size() && line[first] == '/' && (line[first + 1] == '/' || line[first + 1] == '*'))) {
                out += kMathShims;
                mathShimsEmitted = true;
            }
            for (std::size_t ci = 0; ci + 1 < line.size(); ++ci) {
                if (!inBlockComment && line[ci] == '/' && line[ci + 1] == '/') break;
                if (!inBlockComment && line[ci] == '/' && line[ci + 1] == '*') { inBlockComment = true; ++ci; }
                else if (inBlockComment && line[ci] == '*' && line[ci + 1] == '/') { inBlockComment = false; ++ci; }
            }
            stripWord(line, "noperspective");
            stripWord(line, "precise");

            // Strip `binding = N` from `layout(...)` qualifiers (unsupported in GLSL ES 3.00)
            const bool isUniformDecl = containsWord(line, "uniform");
            if (line.find("layout") != std::string::npos) {
                stripLayoutQualifierKey(line, "binding");
                stripLayoutQualifierKey(line, "index");
                if (isUniformDecl) {
                    stripLayoutQualifierKey(line, "location");
                }
            }

            // Strip `uniform` variable initializers (forbidden in GLSL ES 3.00; e.g. Mali S0052)
            // Skip `#` preprocessor lines and uniform interface blocks (`uniform Foo { ... }`).
            if (inUniformInit || (isUniformDecl && (first >= line.size() || line[first] != '#') && line.find('{') == std::string::npos && line.find('=') != std::string::npos)) {
                line = stripUniformInitializers(line, inUniformInit, uniformParenDepth);
            }

            // Replace desktop `gl_ClipDistance` assignments in vertex shaders if present (ignore comments)
            const std::size_t clipPos = isVertex ? line.find("gl_ClipDistance") : std::string::npos;
            const std::size_t commentPos = line.find("//");
            if (clipPos != std::string::npos && (commentPos == std::string::npos || clipPos < commentPos)) {
                out += "; // stripped gl_ClipDistance for GLES3\n";
                pos = end == std::string::npos ? source.size() : end + 1;
                continue;
            }

            out += line;
            out += '\n';
        }

        pos = end == std::string::npos ? source.size() : end + 1;
    }
    // Comprehensive GLSL ES 3.00 int->float promotion pass for strict Mali/Adreno drivers (S0001):
    // handles float declarations initialized with int literals, mixed arithmetic with float vars/literals,
    // ternaries, compound assignments, float-only builtins (pow/sin/cos/floor/...), mixed-arg builtins
    // (min/max/clamp/mix/step/smoothstep), and `return <intLit>;` inside float functions.
    auto promoteMixedIntFloat = [](const std::string& src) -> std::string {
        std::unordered_set<std::string> floatVars = {
            "frameTimeCounter", "frameTime", "sunAngle", "shadowAngle", "rainStrength", "wetness",
            "thunderStrength", "aspectRatio", "viewWidth", "viewHeight", "near", "far", "alphaTestRef",
            "blindness", "nightVision", "screenBrightness", "darknessFactor", "darknessLightFactor",
            "centerDepthSmooth", "fogColor", "skyColor", "cameraPosition", "previousCameraPosition",
            "chunkOffset", "shadowLightPosition", "sunPosition", "moonPosition", "upPosition",
            "entityColor", "gl_Position", "gl_FragCoord", "vaPosition", "vaUV0", "vaColor", "vaNormal",
            "gl_Color", "gl_Normal", "gl_MultiTexCoord0", "gl_MultiTexCoord1", "falconAtlasRows",
            "falconLodCell", "falconLodFloor", "falconLodWaterId", "falconAlphaRef", "irisFogFragCoord"
        };
        std::unordered_set<std::string> intVars = {
            "worldTime", "worldDay", "frameCounter", "moonPhase", "isEyeInWater", "entityId",
            "blockEntityId", "currentRenderedItemId", "heldItemId", "heldItemId2",
            "heldBlockLightValue", "heldBlockLightValue2", "gl_VertexID", "gl_InstanceID",
            "eyeBrightness", "eyeBrightnessSmooth", "falconLodPass"
        };
        const auto isFloatType = [](const std::string& w) {
            return w == "float" || w == "vec2" || w == "vec3" || w == "vec4";
        };
        const auto isIntOrBoolType = [](const std::string& w) {
            return w == "int" || w == "uint" || w == "bool" ||
                   w == "ivec2" || w == "ivec3" || w == "ivec4" ||
                   w == "uvec2" || w == "uvec3" || w == "uvec4" ||
                   w == "bvec2" || w == "bvec3" || w == "bvec4";
        };
        const auto isQual = [](const std::string& w) {
            return w == "const" || w == "uniform" || w == "in" || w == "out" || w == "varying" ||
                   w == "attribute" || w == "highp" || w == "mediump" || w == "lowp" ||
                   w == "flat" || w == "smooth" || w == "centroid" || w == "invariant";
        };
        const auto isFloatOnlyFn = [](const std::string& w) {
            return w == "pow" || w == "sqrt" || w == "inversesqrt" || w == "exp" || w == "log" ||
                   w == "exp2" || w == "log2" || w == "sin" || w == "cos" || w == "tan" ||
                   w == "asin" || w == "acos" || w == "atan" || w == "sinh" || w == "cosh" || w == "tanh" ||
                   w == "fract" || w == "floor" || w == "ceil" || w == "round" || w == "trunc" ||
                   w == "radians" || w == "degrees" || w == "sign" || w == "normalize" ||
                   w == "length" || w == "distance" || w == "dot" || w == "reflect" || w == "refract";
        };
        const auto isMixedArgFn = [](const std::string& w) {
            return w == "max" || w == "min" || w == "clamp" || w == "mix" || w == "step" ||
                   w == "smoothstep" || w == "silk_mod" || w == "silk_fma";
        };
        const auto isFloatLit = [](const std::string& s) {
            return s.find('.') != std::string::npos || s.find('e') != std::string::npos || s.find('E') != std::string::npos ||
                   (!s.empty() && (s.back() == 'f' || s.back() == 'F'));
        };
        const auto isPlainIntLit = [](const std::string& s) {
            if (s.empty()) return false;
            if (s.back() == 'u' || s.back() == 'U' || s.back() == 'f' || s.back() == 'F') return false;
            if (s.find('.') != std::string::npos || s.find('e') != std::string::npos || s.find('E') != std::string::npos) return false;
            if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return false;
            for (char c : s) if (!std::isdigit(static_cast<unsigned char>(c))) return false;
            return true;
        };
        const auto isArithOp = [](const GlslToken& t) {
            return t.kind == GlslToken::Punct && (t.text == "+" || t.text == "-" || t.text == "*" || t.text == "/");
        };
        const auto isFloatVar = [&](const std::string& w) { return floatVars.contains(w) && !intVars.contains(w); };
        const auto isIntUniform = [](const std::string& w) {
            return w == "worldTime" || w == "worldDay" || w == "frameCounter" || w == "moonPhase" ||
                   w == "isEyeInWater" || w == "entityId" || w == "blockEntityId" ||
                   w == "currentRenderedItemId" || w == "heldItemId" || w == "heldItemId2" ||
                   w == "heldBlockLightValue" || w == "heldBlockLightValue2" || w == "gl_VertexID";
        };

        // Pass 1: collect float-typed vs int/bool-typed variable declarations (skip `#` lines).
        {
            bool inComment = false;
            std::size_t lineStart = 0;
            while (lineStart < src.size()) {
                const std::size_t nl = src.find('\n', lineStart);
                const std::size_t lineEnd = nl == std::string::npos ? src.size() : nl;
                const std::string ln = src.substr(lineStart, lineEnd - lineStart);
                std::size_t first = 0;
                while (first < ln.size() && (ln[first] == ' ' || ln[first] == '\t')) ++first;
                if (!inComment && !(first < ln.size() && ln[first] == '#')) {
                    const std::vector<GlslToken> toks = tokenizeGlsl(ln);
                    std::size_t i = 0;
                    while (i < toks.size() && toks[i].kind == GlslToken::Ident && isQual(toks[i].text)) ++i;
                    if (i + 1 < toks.size() && toks[i].kind == GlslToken::Ident &&
                        (isFloatType(toks[i].text) || isIntOrBoolType(toks[i].text))) {
                        const bool asFloat = isFloatType(toks[i].text);
                        const bool isFn = (i + 2 < toks.size() && toks[i + 2].kind == GlslToken::Punct && toks[i + 2].text == "(");
                        if (!isFn) {
                            int depth = 0;
                            for (std::size_t k = i + 1; k < toks.size(); ++k) {
                                if (toks[k].kind == GlslToken::Punct) {
                                    if (toks[k].text == "(" || toks[k].text == "[") ++depth;
                                    else if (toks[k].text == ")" || toks[k].text == "]") --depth;
                                    else if (toks[k].text == ";") break;
                                    else if (toks[k].text == "," && depth == 0) continue;
                                }
                                if (depth == 0 && toks[k].kind == GlslToken::Ident &&
                                    (k == i + 1 || (toks[k - 1].kind == GlslToken::Punct && toks[k - 1].text == ","))) {
                                    if (asFloat) floatVars.insert(toks[k].text);
                                    else intVars.insert(toks[k].text);
                                }
                            }
                        }
                    }
                }
                for (std::size_t ci = 0; ci + 1 < ln.size(); ++ci) {
                    if (!inComment && ln[ci] == '/' && ln[ci + 1] == '/') break;
                    if (!inComment && ln[ci] == '/' && ln[ci + 1] == '*') { inComment = true; ++ci; }
                    else if (inComment && ln[ci] == '*' && ln[ci + 1] == '/') { inComment = false; ++ci; }
                }
                lineStart = nl == std::string::npos ? src.size() : nl + 1;
            }
        }

        // Pass 2: line-by-line promotion edits.
        std::string res;
        res.reserve(src.size() + 256);
        bool inComment = false;
        int braceDepth = 0;
        bool inFloatFunc = false;
        int floatFuncDepth = 0;
        std::size_t lineStart = 0;
        while (lineStart < src.size()) {
            const std::size_t nl = src.find('\n', lineStart);
            const std::size_t lineEnd = nl == std::string::npos ? src.size() : nl;
            std::string ln = src.substr(lineStart, lineEnd - lineStart);
            std::size_t first = 0;
            while (first < ln.size() && (ln[first] == ' ' || ln[first] == '\t')) ++first;
            if (inComment || (first < ln.size() && ln[first] == '#')) {
                res += ln;
            } else {
                const std::vector<GlslToken> toks = tokenizeGlsl(ln);
                std::vector<std::pair<std::size_t, std::pair<std::size_t, std::string>>> edits;
                const auto addEdit = [&edits](std::size_t s, std::size_t e, std::string repl) {
                    edits.push_back({s, {e, std::move(repl)}});
                };
                // Detect entering a top-level `float funcName(...)` definition.
                if (braceDepth == 0) {
                    std::size_t i = 0;
                    while (i < toks.size() && toks[i].kind == GlslToken::Ident && isQual(toks[i].text)) ++i;
                    if (i + 2 < toks.size() && toks[i].kind == GlslToken::Ident && toks[i].text == "float" &&
                        toks[i + 1].kind == GlslToken::Ident && toks[i + 2].kind == GlslToken::Punct && toks[i + 2].text == "(" &&
                        !(toks.back().kind == GlslToken::Punct && toks.back().text == ";")) {
                        inFloatFunc = true;
                        floatFuncDepth = 0;
                    }
                }
                // Check `float x = 0;` / `const float k = 1, m = -2;` declarations.
                {
                    std::size_t i = 0;
                    while (i < toks.size() && toks[i].kind == GlslToken::Ident && isQual(toks[i].text)) ++i;
                    if (i + 2 < toks.size() && toks[i].kind == GlslToken::Ident && toks[i].text == "float") {
                        int d = 0;
                        for (std::size_t k = i + 1; k + 1 < toks.size(); ++k) {
                            if (toks[k].kind == GlslToken::Punct) {
                                if (toks[k].text == "(" || toks[k].text == "[") ++d;
                                else if (toks[k].text == ")" || toks[k].text == "]") --d;
                                else if (toks[k].text == ";" && d == 0) break;
                                else if (d == 0 && toks[k].text == "=") {
                                    std::size_t valIdx = k + 1;
                                    if (valIdx < toks.size() && toks[valIdx].kind == GlslToken::Punct && (toks[valIdx].text == "-" || toks[valIdx].text == "+")) ++valIdx;
                                    if (valIdx < toks.size() && toks[valIdx].kind == GlslToken::Number && isPlainIntLit(toks[valIdx].text)) {
                                        const bool ends = (valIdx + 1 >= toks.size()) ||
                                                          (toks[valIdx + 1].kind == GlslToken::Punct && (toks[valIdx + 1].text == ";" || toks[valIdx + 1].text == ","));
                                        if (ends) addEdit(toks[valIdx].start, toks[valIdx].end, toks[valIdx].text + ".0");
                                    }
                                }
                            }
                        }
                    }
                }
                // Check `return <plainIntLit>;` inside a `float` function.
                if (inFloatFunc) {
                    for (std::size_t ti = 0; ti + 1 < toks.size(); ++ti) {
                        if (toks[ti].kind == GlslToken::Ident && toks[ti].text == "return") {
                            std::size_t vi = ti + 1;
                            if (vi < toks.size() && toks[vi].kind == GlslToken::Punct && (toks[vi].text == "-" || toks[vi].text == "+")) ++vi;
                            if (vi + 1 < toks.size() && toks[vi].kind == GlslToken::Number && isPlainIntLit(toks[vi].text) &&
                                toks[vi + 1].kind == GlslToken::Punct && toks[vi + 1].text == ";") {
                                addEdit(toks[vi].start, toks[vi].end, toks[vi].text + ".0");
                            }
                        }
                    }
                }
                // Check `<floatVar> =/+/-/*// <plainIntLit>;`
                for (std::size_t ti = 1; ti + 1 < toks.size(); ++ti) {
                    const GlslToken& op = toks[ti];
                    if (op.kind != GlslToken::Punct) continue;
                    if (op.text != "=" && op.text != "+=" && op.text != "-=" && op.text != "*=" && op.text != "/=") continue;
                    const GlslToken& lhs = toks[ti - 1];
                    if (lhs.kind != GlslToken::Ident || !isFloatVar(lhs.text)) continue;
                    std::size_t vi = ti + 1;
                    if (vi < toks.size() && toks[vi].kind == GlslToken::Punct && (toks[vi].text == "-" || toks[vi].text == "+")) ++vi;
                    if (vi < toks.size() && toks[vi].kind == GlslToken::Number && isPlainIntLit(toks[vi].text)) {
                        const bool ends = (vi + 1 >= toks.size()) ||
                                          (toks[vi + 1].kind == GlslToken::Punct && (toks[vi + 1].text == ";" || toks[vi + 1].text == "," || toks[vi + 1].text == ")"));
                        if (ends) addEdit(toks[vi].start, toks[vi].end, toks[vi].text + ".0");
                    }
                }
                // Check mixed binary arithmetic and ternary `:`
                for (std::size_t ti = 1; ti + 1 < toks.size(); ++ti) {
                    const bool arith = isArithOp(toks[ti]);
                    const bool colon = (toks[ti].kind == GlslToken::Punct && toks[ti].text == ":");
                    if (!arith && !colon) continue;
                    const GlslToken& lhs = toks[ti - 1];
                    const GlslToken& rhs = toks[ti + 1];
                    const bool lhsIsCallOrSub = (ti >= 2 && toks[ti - 1].kind == GlslToken::Punct && (toks[ti - 1].text == ")" || toks[ti - 1].text == "]"));
                    const bool lhsMember = (ti >= 2 && toks[ti - 2].kind == GlslToken::Punct && toks[ti - 2].text == ".");
                    const bool rhsMember = (ti + 2 < toks.size() && toks[ti + 2].kind == GlslToken::Punct && toks[ti + 2].text == ".");
                    const bool lhsIndex = (ti >= 2 && toks[ti - 2].kind == GlslToken::Punct && toks[ti - 2].text == "[");
                    const bool rhsIndex = (ti + 2 < toks.size() && toks[ti + 2].kind == GlslToken::Punct && toks[ti + 2].text == "]");
                    const bool lhsCall = (ti >= 1 && toks[ti - 1].kind == GlslToken::Ident && toks[ti].kind == GlslToken::Punct && toks[ti].text == "(");
                    (void)lhsIsCallOrSub;
                    (void)lhsCall;
                    const bool lhsFloat = (lhs.kind == GlslToken::Number && isFloatLit(lhs.text)) ||
                                          (!lhsMember && lhs.kind == GlslToken::Ident && isFloatVar(lhs.text));
                    const bool rhsFloat = (rhs.kind == GlslToken::Number && isFloatLit(rhs.text)) ||
                                          (!rhsMember && rhs.kind == GlslToken::Ident && isFloatVar(rhs.text) &&
                                           !(ti + 2 < toks.size() && toks[ti + 2].kind == GlslToken::Punct && toks[ti + 2].text == "("));
                    const bool lhsPlainInt = !lhsIndex && lhs.kind == GlslToken::Number && isPlainIntLit(lhs.text);
                    const bool rhsPlainInt = !rhsIndex && rhs.kind == GlslToken::Number && isPlainIntLit(rhs.text);
                    const bool lhsIntUni = arith && !lhsMember && lhs.kind == GlslToken::Ident && isIntUniform(lhs.text);
                    const bool rhsIntUni = arith && !rhsMember && rhs.kind == GlslToken::Ident && isIntUniform(rhs.text);
                    if ((lhsPlainInt || lhsIntUni) && rhsFloat) {
                        addEdit(lhs.start, lhs.end, lhsPlainInt ? (lhs.text + ".0") : ("float(" + lhs.text + ")"));
                    } else if (lhsFloat && (rhsPlainInt || rhsIntUni)) {
                        addEdit(rhs.start, rhs.end, rhsPlainInt ? (rhs.text + ".0") : ("float(" + rhs.text + ")"));
                    }
                }
                // Check float-only and mixed-arg built-in function calls on this line.
                for (std::size_t ti = 0; ti + 2 < toks.size(); ++ti) {
                    if (toks[ti].kind != GlslToken::Ident) continue;
                    if (toks[ti + 1].kind != GlslToken::Punct || toks[ti + 1].text != "(") continue;
                    if (ti > 0 && toks[ti - 1].kind == GlslToken::Punct && toks[ti - 1].text == ".") continue;
                    const bool floatOnly = isFloatOnlyFn(toks[ti].text);
                    const bool mixedFn = isMixedArgFn(toks[ti].text);
                    if (!floatOnly && !mixedFn) continue;
                    // Gather top-level arguments inside (...)
                    int depth = 1;
                    std::size_t argStart = ti + 2;
                    std::vector<std::pair<std::size_t, std::size_t>> args;
                    std::size_t k = ti + 2;
                    while (k < toks.size() && depth > 0) {
                        if (toks[k].kind == GlslToken::Punct) {
                            if (toks[k].text == "(") ++depth;
                            else if (toks[k].text == ")") {
                                --depth;
                                if (depth == 0) {
                                    if (k > argStart) args.push_back({argStart, k});
                                    break;
                                }
                            } else if (toks[k].text == "," && depth == 1) {
                                if (k > argStart) args.push_back({argStart, k});
                                argStart = k + 1;
                            }
                        }
                        ++k;
                    }
                    bool anyFloat = floatOnly;
                    if (!anyFloat) {
                        for (const auto& [a0, a1] : args) {
                            for (std::size_t j = a0; j < a1; ++j) {
                                if ((toks[j].kind == GlslToken::Number && isFloatLit(toks[j].text)) ||
                                    (toks[j].kind == GlslToken::Ident && (isFloatVar(toks[j].text) || isFloatOnlyFn(toks[j].text) ||
                                                                          toks[j].text == "vec2" || toks[j].text == "vec3" || toks[j].text == "vec4"))) {
                                    anyFloat = true;
                                    break;
                                }
                            }
                            if (anyFloat) break;
                        }
                    }
                    if (anyFloat) {
                        for (const auto& [a0, a1] : args) {
                            if (a1 == a0 + 1 && toks[a0].kind == GlslToken::Number && isPlainIntLit(toks[a0].text)) {
                                addEdit(toks[a0].start, toks[a0].end, toks[a0].text + ".0");
                            } else if (a1 == a0 + 2 && toks[a0].kind == GlslToken::Punct && (toks[a0].text == "-" || toks[a0].text == "+") &&
                                       toks[a0 + 1].kind == GlslToken::Number && isPlainIntLit(toks[a0 + 1].text)) {
                                addEdit(toks[a0 + 1].start, toks[a0 + 1].end, toks[a0 + 1].text + ".0");
                            }
                        }
                    }
                }
                if (edits.empty()) {
                    res += ln;
                } else {
                    std::sort(edits.begin(), edits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                    std::size_t cur = 0;
                    for (const auto& ed : edits) {
                        if (ed.first < cur) continue;
                        res.append(ln, cur, ed.first - cur);
                        res += ed.second.second;
                        cur = ed.second.first;
                    }
                    res.append(ln, cur, ln.size() - cur);
                }
                for (const GlslToken& t : toks) {
                    if (t.kind == GlslToken::Punct && t.text == "{") {
                        ++braceDepth;
                        if (inFloatFunc) ++floatFuncDepth;
                    } else if (t.kind == GlslToken::Punct && t.text == "}") {
                        if (braceDepth > 0) --braceDepth;
                        if (inFloatFunc) {
                            --floatFuncDepth;
                            if (floatFuncDepth <= 0) inFloatFunc = false;
                        }
                    }
                }
            }
            for (std::size_t ci = 0; ci + 1 < ln.size(); ++ci) {
                if (!inComment && ln[ci] == '/' && ln[ci + 1] == '/') break;
                if (!inComment && ln[ci] == '/' && ln[ci + 1] == '*') { inComment = true; ++ci; }
                else if (inComment && ln[ci] == '*' && ln[ci + 1] == '/') { inComment = false; ++ci; }
            }
            if (nl != std::string::npos) res += '\n';
            lineStart = nl == std::string::npos ? src.size() : nl + 1;
        }
        return res;
    };
    auto rewriteBuiltinCalls = [](const std::string& src) -> std::string {
        const auto isTypeTok = [](const std::string& w) {
            return w == "float" || w == "int" || w == "uint" || w == "bool" || w == "void" ||
                   w == "vec2" || w == "vec3" || w == "vec4" ||
                   w == "ivec2" || w == "ivec3" || w == "ivec4" ||
                   w == "uvec2" || w == "uvec3" || w == "uvec4";
        };
        const auto hasUserFmaDef = [&isTypeTok](const std::string& s) {
            const std::vector<GlslToken> all = tokenizeGlsl(s);
            for (std::size_t i = 1; i + 1 < all.size(); ++i) {
                if (all[i].kind == GlslToken::Ident && all[i].text == "fma" &&
                    all[i + 1].kind == GlslToken::Punct && all[i + 1].text == "(" &&
                    all[i - 1].kind == GlslToken::Ident && isTypeTok(all[i - 1].text)) {
                    return true;
                }
            }
            return false;
        };
        const bool rewriteFma = !hasUserFmaDef(src);
        std::string res;
        res.reserve(src.size() + 128);
        bool inComment = false;
        std::size_t lineStart = 0;
        while (lineStart < src.size()) {
            const std::size_t nl = src.find('\n', lineStart);
            const std::size_t lineEnd = nl == std::string::npos ? src.size() : nl;
            std::string ln = src.substr(lineStart, lineEnd - lineStart);
            std::size_t first = 0;
            while (first < ln.size() && (ln[first] == ' ' || ln[first] == '\t')) ++first;
            if (inComment || (first < ln.size() && ln[first] == '#')) {
                res += ln;
            } else {
                const std::vector<GlslToken> toks = tokenizeGlsl(ln);
                std::vector<std::pair<std::size_t, std::pair<std::size_t, std::string>>> edits;
                for (std::size_t ti = 0; ti + 1 < toks.size(); ++ti) {
                    const GlslToken& t = toks[ti];
                    if (t.kind != GlslToken::Ident) continue;
                    if (toks[ti + 1].kind != GlslToken::Punct || toks[ti + 1].text != "(") continue;
                    const bool isMember = (ti > 0 && toks[ti - 1].kind == GlslToken::Punct && toks[ti - 1].text == ".");
                    if (isMember) continue;
                    if (t.text == "mod") {
                        edits.push_back({t.start, {t.end, "silk_mod"}});
                    } else if (rewriteFma && t.text == "fma") {
                        edits.push_back({t.start, {t.end, "silk_fma"}});
                    }
                }
                if (edits.empty()) {
                    res += ln;
                } else {
                    std::size_t cur = 0;
                    for (const auto& ed : edits) {
                        if (ed.first < cur) continue;
                        res.append(ln, cur, ed.first - cur);
                        res += ed.second.second;
                        cur = ed.second.first;
                    }
                    res.append(ln, cur, ln.size() - cur);
                }
            }
            for (std::size_t ci = 0; ci + 1 < ln.size(); ++ci) {
                if (!inComment && ln[ci] == '/' && ln[ci + 1] == '/') break;
                if (!inComment && ln[ci] == '/' && ln[ci + 1] == '*') { inComment = true; ++ci; }
                else if (inComment && ln[ci] == '*' && ln[ci + 1] == '/') { inComment = false; ++ci; }
            }
            if (nl != std::string::npos) res += '\n';
            lineStart = nl == std::string::npos ? src.size() : nl + 1;
        }
        return res;
    };
    return hoistNonConstGlobalInitializers(rewriteUnsizedArrayConstructors(rewriteBuiltinCalls(promoteMixedIntFloat(out))));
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
