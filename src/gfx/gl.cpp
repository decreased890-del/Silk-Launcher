#include "falcon/gfx/gl.hpp"

#ifdef __ANDROID__
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <dlfcn.h>
#else
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace falcon::gl {

#define FALCON_GL_DEFINE(ret, name, args) PFN_##name name = nullptr;
FALCON_GL_FUNCTIONS(FALCON_GL_DEFINE)
FALCON_GL_OPTIONAL_FUNCTIONS(FALCON_GL_DEFINE)
#undef FALCON_GL_DEFINE

int contextMajor = 0;
int contextMinor = 0;
namespace {
bool gOpenGl31 = false;
int gMaxArrayTextureLayers = 2048;

#ifdef __ANDROID__
void* glesLib() {
    static void* lib = dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL);
    return lib;
}

void* resolveGles(const char* name) {
    if (void* sym = reinterpret_cast<void*>(eglGetProcAddress(name))) return sym;
    if (void* lib = glesLib()) {
        if (void* sym = dlsym(lib, name)) return sym;
    }
    return dlsym(RTLD_DEFAULT, name);
}

using PFN_DepthRangef = void(APIENTRY*)(GLfloat, GLfloat);
using PFN_GetQueryObjectuiv = void(APIENTRY*)(GLuint, GLenum, GLuint*);
PFN_DepthRangef gRealDepthRangef = nullptr;
PFN_GetQueryObjectuiv gRealGetQueryObjectuiv = nullptr;
PFN_Enable gRealEnable = nullptr;
PFN_Disable gRealDisable = nullptr;
PFN_Enablei gRealEnablei = nullptr;
PFN_Disablei gRealDisablei = nullptr;
PFN_TexImage2D gRealTexImage2D = nullptr;

void APIENTRY androidDepthRange(double nearVal, double farVal) {
    if (gRealDepthRangef != nullptr) gRealDepthRangef(static_cast<GLfloat>(nearVal), static_cast<GLfloat>(farVal));
}

void APIENTRY androidBindFragDataLocation(GLuint, GLuint, const GLchar*) {
    // OpenGL ES 3.0 uses layout(location = N) directly in GLSL 300 es.
}

void APIENTRY androidEnable(GLenum cap) {
    if (cap == TEXTURE_CUBE_MAP_SEAMLESS) return;  // always seamless in GLES 3.0
    if (gRealEnable != nullptr) gRealEnable(cap);
}

void APIENTRY androidDisable(GLenum cap) {
    if (cap == TEXTURE_CUBE_MAP_SEAMLESS) return;
    if (gRealDisable != nullptr) gRealDisable(cap);
}

void APIENTRY androidEnablei(GLenum cap, GLuint index) {
    if (gRealEnablei != nullptr) {
        gRealEnablei(cap, index);
    } else if (index == 0 && gRealEnable != nullptr) {
        gRealEnable(cap);
    }
}

void APIENTRY androidDisablei(GLenum cap, GLuint index) {
    if (gRealDisablei != nullptr) {
        gRealDisablei(cap, index);
    } else if (index == 0 && gRealDisable != nullptr) {
        gRealDisable(cap);
    }
}

void APIENTRY androidGetQueryObjectiv(GLuint id, GLenum pname, GLint* params) {
    if (params == nullptr) return;
    if (gRealGetQueryObjectuiv != nullptr) {
        GLuint val = 0;
        gRealGetQueryObjectuiv(id, pname, &val);
        *params = static_cast<GLint>(val);
    } else {
        *params = 0;
    }
}

void APIENTRY androidTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* data) {
    if (gRealTexImage2D == nullptr) return;
    // OpenGL ES 3.0 requires sized internal format GL_DEPTH_COMPONENT24 (0x81A6) rather than unsized GL_DEPTH_COMPONENT (0x1902).
    if (internalformat == 0x1902) {
        internalformat = 0x81A6;
        if (type == FLOAT) type = UNSIGNED_INT;
    }
    gRealTexImage2D(target, level, internalformat, width, height, border, format, type, data);
}
#endif
}

void load() {
    std::string missing;
#ifdef __ANDROID__
    gRealDepthRangef = reinterpret_cast<PFN_DepthRangef>(resolveGles("glDepthRangef"));
    gRealGetQueryObjectuiv = reinterpret_cast<PFN_GetQueryObjectuiv>(resolveGles("glGetQueryObjectuiv"));
    gRealEnable = reinterpret_cast<PFN_Enable>(resolveGles("glEnable"));
    gRealDisable = reinterpret_cast<PFN_Disable>(resolveGles("glDisable"));
    gRealEnablei = reinterpret_cast<PFN_Enablei>(resolveGles("glEnablei"));
    if (gRealEnablei == nullptr) gRealEnablei = reinterpret_cast<PFN_Enablei>(resolveGles("glEnableiEXT"));
    gRealDisablei = reinterpret_cast<PFN_Disablei>(resolveGles("glDisablei"));
    if (gRealDisablei == nullptr) gRealDisablei = reinterpret_cast<PFN_Disablei>(resolveGles("glDisableiEXT"));
    gRealTexImage2D = reinterpret_cast<PFN_TexImage2D>(resolveGles("glTexImage2D"));

#define FALCON_GL_LOAD(ret, name, args)                                            \
    name = reinterpret_cast<PFN_##name>(resolveGles("gl" #name));                  \
    if (name == nullptr) missing += " gl" #name;
    FALCON_GL_FUNCTIONS(FALCON_GL_LOAD)
#undef FALCON_GL_LOAD

    // Install OpenGL ES 3.0 compatibility shims and remove those from missing list.
    DepthRange = &androidDepthRange;
    BindFragDataLocation = &androidBindFragDataLocation;
    Enable = &androidEnable;
    Disable = &androidDisable;
    Enablei = &androidEnablei;
    Disablei = &androidDisablei;
    GetQueryObjectiv = &androidGetQueryObjectiv;
    TexImage2D = &androidTexImage2D;

    missing.clear();
#define FALCON_GL_CHECK_ANDROID(ret, name, args) \
    if (name == nullptr) missing += " gl" #name;
    FALCON_GL_FUNCTIONS(FALCON_GL_CHECK_ANDROID)
#undef FALCON_GL_CHECK_ANDROID
    if (!missing.empty()) {
        throw std::runtime_error("OpenGL ES 3.0 is required; missing entry points:" + missing);
    }

    const char* version = reinterpret_cast<const char*>(GetString(VERSION));
    contextMajor = 3;
    contextMinor = 0;
    if (version != nullptr) {
        const char* es = std::strstr(version, "OpenGL ES ");
        if (es != nullptr) std::sscanf(es + 10, "%d.%d", &contextMajor, &contextMinor);
        else std::sscanf(version, "%d.%d", &contextMajor, &contextMinor);
    }

#define FALCON_GL_LOAD_OPTIONAL(ret, name, args) name = reinterpret_cast<PFN_##name>(resolveGles("gl" #name));
    FALCON_GL_OPTIONAL_FUNCTIONS(FALCON_GL_LOAD_OPTIONAL)
#undef FALCON_GL_LOAD_OPTIONAL

    // Core GLES 3.x does not include GL_TIME_ELAPSED timer queries (requires EXT_disjoint_timer_query);
    // leaving GetQueryObjectui64v null makes WorldRenderer::measureGpu cleanly skip GPU timer queries.
    GetQueryObjectui64v = nullptr;
    MultiDrawElementsIndirect = nullptr;
    MultiDrawElementsBaseVertex = nullptr;

    // On Android, eglGetProcAddress can return a non-null dispatch trampoline even when the context
    // is only GLES 3.0/3.1 and lacks glDrawElementsBaseVertex. Only expose it when GLES >= 3.2 or
    // the OES/EXT extension is explicitly advertised; otherwise Falcon uses its VertexAttribPointer fallback.
    const char* extensions = reinterpret_cast<const char*>(GetString(GL_EXTENSIONS));
    const bool hasBaseVertexExt = extensions != nullptr &&
        (std::strstr(extensions, "GL_OES_draw_elements_base_vertex") != nullptr ||
         std::strstr(extensions, "GL_EXT_draw_elements_base_vertex") != nullptr);
    const bool hasBaseVertexCore = (contextMajor > 3 || (contextMajor == 3 && contextMinor >= 2));
    if (hasBaseVertexCore || hasBaseVertexExt) {
        if (DrawElementsBaseVertex == nullptr) {
            DrawElementsBaseVertex = reinterpret_cast<PFN_DrawElementsBaseVertex>(resolveGles("glDrawElementsBaseVertexOES"));
        }
        if (DrawElementsBaseVertex == nullptr) {
            DrawElementsBaseVertex = reinterpret_cast<PFN_DrawElementsBaseVertex>(resolveGles("glDrawElementsBaseVertexEXT"));
        }
    } else {
        DrawElementsBaseVertex = nullptr;
    }

    ::GLint maxLayers = 256;
    ::glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &maxLayers);
    gMaxArrayTextureLayers = maxLayers >= 256 ? static_cast<int>(maxLayers) : 256;
#else
#define FALCON_GL_LOAD(ret, name, args)                                                  \
    name = reinterpret_cast<PFN_##name>(glfwGetProcAddress("gl" #name));               \
    if (name == nullptr) missing += " gl" #name;
    FALCON_GL_FUNCTIONS(FALCON_GL_LOAD)
#undef FALCON_GL_LOAD
    if (!missing.empty()) {
        throw std::runtime_error("OpenGL 3.1 is required; missing entry points:" + missing);
    }
    // The newer entry points are optional: their absence only means the older way of drawing is used.
#define FALCON_GL_LOAD_OPTIONAL(ret, name, args) name = reinterpret_cast<PFN_##name>(glfwGetProcAddress("gl" #name));
    FALCON_GL_OPTIONAL_FUNCTIONS(FALCON_GL_LOAD_OPTIONAL)
#undef FALCON_GL_LOAD_OPTIONAL
    const char* version = reinterpret_cast<const char*>(GetString(VERSION));
    if (version == nullptr || std::sscanf(version, "%d.%d", &contextMajor, &contextMinor) != 2) {
        contextMajor = 3;
        contextMinor = 3;
    }
    if (std::getenv("FALCON_NO_BASEVERTEX") != nullptr) DrawElementsBaseVertex = nullptr;  // (to test the 3.1 fallback on a newer driver)
#endif
}

void requestOpenGl31(bool on) { gOpenGl31 = on; }

bool openGl31Mode() { return gOpenGl31; }

int glslVersion() {
#ifdef __ANDROID__
    return 300;
#else
    if (gOpenGl31) return 140;
    static const bool force140 = std::getenv("FALCON_GLSL140") != nullptr;  // (to test the 1.40 shader rewrite on a newer context)
    if (force140) return 140;
    return (contextMajor > 3 || (contextMajor == 3 && contextMinor >= 3)) ? 330 : 140;
#endif
}

bool multiDrawIndirectAvailable() {
#ifdef __ANDROID__
    return false;  // OpenGL ES 3.x does not have desktop glMultiDrawElementsIndirect
#else
    if (gOpenGl31) return false;  // (the 3.1 path does not use 4.3 entry points, even where a compatibility driver happens to have them)
    static const bool forcedOff = std::getenv("FALCON_NO_MDI") != nullptr;  // (to compare with the one-call-per-section way of drawing)
    return !forcedOff && MultiDrawElementsIndirect != nullptr && (contextMajor > 4 || (contextMajor == 4 && contextMinor >= 3));
#endif
}

bool computeShadersAvailable() {
#ifdef __ANDROID__
    // Shaders are currently adapted to GLSL ES 3.00 (#version 300 es); keep compute shaders disabled on Android.
    return false;
#else
    if (gOpenGl31) return false;
    static const bool forcedOff = std::getenv("FALCON_NO_COMPUTE") != nullptr;
    return !forcedOff && DispatchCompute != nullptr && (contextMajor > 4 || (contextMajor == 4 && contextMinor >= 3));
#endif
}

int maxArrayTextureLayers() { return gMaxArrayTextureLayers; }

bool vrsAvailable() {
#ifdef __ANDROID__
    return false;
#else
    if (gOpenGl31) return false;
    static const bool forcedOff = std::getenv("FALCON_NO_VRS") != nullptr;
    // VRS requires GL_EXT_shading_rate_image or GL_NV_shading_rate_image
    // Check for the palette function which is part of the extension
    return !forcedOff && GetShadingRateImagePaletteNV != nullptr &&
           (contextMajor > 4 || (contextMajor == 4 && contextMinor >= 5));
#endif
}

}  // namespace falcon::gl
