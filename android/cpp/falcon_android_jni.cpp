#include "falcon/platform/android_bridge.hpp"

#include "app.hpp"
#include "http.hpp"
#include "util.hpp"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace falcon {
int androidClientMain(int argc, char** argv);
}

namespace {

JavaVM* g_vm = nullptr;
std::mutex g_hostMutex;
jobject g_hostObj = nullptr;
jobject g_launcherHostObj = nullptr;

struct ScopedJniEnv {
    JNIEnv* env = nullptr;
    bool attached = false;

    ScopedJniEnv() {
        if (g_vm == nullptr) return;
        const jint st = g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
        if (st == JNI_EDETACHED) {
            if (g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
                attached = true;
            } else {
                env = nullptr;
            }
        } else if (st != JNI_OK) {
            env = nullptr;
        }
    }

    ~ScopedJniEnv() {
        if (attached && g_vm != nullptr) g_vm->DetachCurrentThread();
    }

    ScopedJniEnv(const ScopedJniEnv&) = delete;
    ScopedJniEnv& operator=(const ScopedJniEnv&) = delete;
};

std::string fromJString(JNIEnv* env, jstring js) {
    if (js == nullptr) return {};
    const char* utf = env->GetStringUTFChars(js, nullptr);
    if (utf == nullptr) return {};
    std::string out(utf);
    env->ReleaseStringUTFChars(js, utf);
    return out;
}

jstring toJString(JNIEnv* env, const std::string& s) {
    return env->NewStringUTF(s.c_str());
}

void clearException(JNIEnv* env, const char* where) {
    if (env->ExceptionCheck()) {
        __android_log_print(ANDROID_LOG_ERROR, "FalconJNI", "Java exception in %s", where);
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
}

jobject copyHostRef(jobject& slot) {
    std::lock_guard<std::mutex> lock(g_hostMutex);
    return slot;
}

// ---- Launcher native state ----------------------------------------------------------------------------------------------------------------------------------

std::mutex g_launcherMutex;
std::unique_ptr<launcher::HttpClient> g_http;
std::unique_ptr<launcher::App> g_app;

std::mutex g_signInMutex;
std::atomic<std::int64_t> g_nextSignInId{1};
std::unordered_map<std::int64_t, std::function<void(const std::string&, const std::string&)>> g_signInCallbacks;

void callHostVoidString(jobject target, const char* method, const std::string& arg) {
    if (target == nullptr) return;
    ScopedJniEnv scoped;
    if (scoped.env == nullptr) return;
    JNIEnv* env = scoped.env;
    jclass cls = env->GetObjectClass(target);
    if (cls == nullptr) return;
    jmethodID mid = env->GetMethodID(cls, method, "(Ljava/lang/String;)V");
    if (mid != nullptr) {
        jstring jarg = toJString(env, arg);
        env->CallVoidMethod(target, mid, jarg);
        env->DeleteLocalRef(jarg);
        clearException(env, method);
    }
    env->DeleteLocalRef(cls);
}

void callHostVoidBool(jobject target, const char* method, bool arg) {
    if (target == nullptr) return;
    ScopedJniEnv scoped;
    if (scoped.env == nullptr) return;
    JNIEnv* env = scoped.env;
    jclass cls = env->GetObjectClass(target);
    if (cls == nullptr) return;
    jmethodID mid = env->GetMethodID(cls, method, "(Z)V");
    if (mid != nullptr) {
        env->CallVoidMethod(target, mid, arg ? JNI_TRUE : JNI_FALSE);
        clearException(env, method);
    }
    env->DeleteLocalRef(cls);
}

void callHostVoid(jobject target, const char* method) {
    if (target == nullptr) return;
    ScopedJniEnv scoped;
    if (scoped.env == nullptr) return;
    JNIEnv* env = scoped.env;
    jclass cls = env->GetObjectClass(target);
    if (cls == nullptr) return;
    jmethodID mid = env->GetMethodID(cls, method, "()V");
    if (mid != nullptr) {
        env->CallVoidMethod(target, mid);
        clearException(env, method);
    }
    env->DeleteLocalRef(cls);
}

}  // namespace

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    return JNI_VERSION_1_6;
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInitHost(
    JNIEnv* env, jclass, jstring jDataDir, jstring jCacheDir, jobject jHostObj) {
    const std::string dataDir = fromJString(env, jDataDir);
    (void)jCacheDir;
    falcon::android::setDataDir(dataDir);
    if (!dataDir.empty()) {
        setenv("FALCON_LAUNCHER_HOME", dataDir.c_str(), 1);
    }

    {
        std::lock_guard<std::mutex> lock(g_hostMutex);
        if (g_hostObj != nullptr) env->DeleteGlobalRef(g_hostObj);
        g_hostObj = jHostObj != nullptr ? env->NewGlobalRef(jHostObj) : nullptr;
    }

    falcon::android::HostCallbacks cb;
    cb.getClipboardText = []() -> std::string {
        jobject host = copyHostRef(g_hostObj);
        if (host == nullptr) return {};
        ScopedJniEnv scoped;
        if (scoped.env == nullptr) return {};
        JNIEnv* e = scoped.env;
        jclass cls = e->GetObjectClass(host);
        if (cls == nullptr) return {};
        jmethodID mid = e->GetMethodID(cls, "getClipboardText", "()Ljava/lang/String;");
        std::string out;
        if (mid != nullptr) {
            auto* res = static_cast<jstring>(e->CallObjectMethod(host, mid));
            clearException(e, "getClipboardText");
            if (res != nullptr) {
                out = fromJString(e, res);
                e->DeleteLocalRef(res);
            }
        }
        e->DeleteLocalRef(cls);
        return out;
    };
    cb.setClipboardText = [](const std::string& text) {
        callHostVoidString(copyHostRef(g_hostObj), "setClipboardText", text);
    };
    cb.openWebAddress = [](const std::string& url) {
        callHostVoidString(copyHostRef(g_hostObj), "openUrl", url);
    };
    cb.openFolder = [](const std::string& path) {
        callHostVoidString(copyHostRef(g_hostObj), "openFolder", path);
    };
    cb.showErrorDialog = [](const std::string& title, const std::string& message) {
        jobject host = copyHostRef(g_hostObj);
        if (host == nullptr) return;
        ScopedJniEnv scoped;
        if (scoped.env == nullptr) return;
        JNIEnv* e = scoped.env;
        jclass cls = e->GetObjectClass(host);
        if (cls == nullptr) return;
        jmethodID mid = e->GetMethodID(cls, "showErrorDialog", "(Ljava/lang/String;Ljava/lang/String;)V");
        if (mid != nullptr) {
            jstring jt = toJString(e, title);
            jstring jm = toJString(e, message);
            e->CallVoidMethod(host, mid, jt, jm);
            e->DeleteLocalRef(jt);
            e->DeleteLocalRef(jm);
            clearException(e, "showErrorDialog");
        }
        e->DeleteLocalRef(cls);
    };
    cb.onCursorCaptured = [](bool captured) {
        callHostVoidBool(copyHostRef(g_hostObj), "onCursorCapturedChanged", captured);
    };
    cb.onSoftKeyboard = [](bool show) {
        callHostVoidBool(copyHostRef(g_hostObj), "onSoftKeyboardRequested", show);
    };
    cb.decodeImage = [](const unsigned char* data, std::size_t size) -> std::vector<unsigned char> {
        jobject host = copyHostRef(g_hostObj);
        if (host == nullptr || data == nullptr || size == 0) return {};
        ScopedJniEnv scoped;
        if (scoped.env == nullptr) return {};
        JNIEnv* e = scoped.env;
        jclass cls = e->GetObjectClass(host);
        if (cls == nullptr) return {};
        jmethodID mid = e->GetMethodID(cls, "decodeImage", "([B)[B");
        std::vector<unsigned char> out;
        if (mid != nullptr) {
            jbyteArray input = e->NewByteArray(static_cast<jsize>(size));
            if (input != nullptr) {
                e->SetByteArrayRegion(input, 0, static_cast<jsize>(size), reinterpret_cast<const jbyte*>(data));
                auto* res = static_cast<jbyteArray>(e->CallObjectMethod(host, mid, input));
                e->DeleteLocalRef(input);
                clearException(e, "decodeImage");
                if (res != nullptr) {
                    const jsize len = e->GetArrayLength(res);
                    if (len > 8) {
                        out.resize(static_cast<std::size_t>(len));
                        e->GetByteArrayRegion(res, 0, len, reinterpret_cast<jbyte*>(out.data()));
                    }
                    e->DeleteLocalRef(res);
                }
            }
        }
        e->DeleteLocalRef(cls);
        return out;
    };
    falcon::android::setHostCallbacks(std::move(cb));
}

// ---- Launcher JNI -------------------------------------------------------------------------------------------------------------------------------------------

JNIEXPORT jboolean JNICALL Java_com_falcon_launcher_NativeBridge_nativeLauncherStart(
    JNIEnv* env, jclass, jobject jLauncherHost, jboolean jMock, jstring jMockState) {
    {
        std::lock_guard<std::mutex> lock(g_hostMutex);
        if (g_launcherHostObj != nullptr) env->DeleteGlobalRef(g_launcherHostObj);
        g_launcherHostObj = jLauncherHost != nullptr ? env->NewGlobalRef(jLauncherHost) : nullptr;
    }

    std::lock_guard<std::mutex> lock(g_launcherMutex);
    if (g_app != nullptr) {
        g_app->shutdown();
        g_app.reset();
    }
    g_http = launcher::makeSystemHttpClient(std::string("FalconLauncher/") + FALCON_LAUNCHER_VERSION);

    launcher::AppOptions options;
    options.mock = (jMock == JNI_TRUE);
    options.mockState = fromJString(env, jMockState);
    if (const char* cid = std::getenv("FALCON_MS_CLIENT_ID"); cid != nullptr && *cid != '\0') {
        options.clientId = cid;
    } else if (std::string(FALCON_LAUNCHER_MS_CLIENT_ID).size() > 0) {
        options.clientId = FALCON_LAUNCHER_MS_CLIENT_ID;
    } else {
        options.clientId = launcher::kDefaultMinecraftClientId;
    }

    launcher::AppHooks hooks;
    hooks.emit = [](const std::string& json) {
        callHostVoidString(copyHostRef(g_launcherHostObj), "onLauncherEvent", json);
    };
    hooks.gameRunning = [](bool running) {
        callHostVoidBool(copyHostRef(g_launcherHostObj), "onLauncherGameRunning", running);
    };
    hooks.quit = []() {
        callHostVoid(copyHostRef(g_launcherHostObj), "onLauncherQuit");
    };
    hooks.beginSignIn = [](const std::string& startUrl, const std::string& redirectPrefix,
                           std::function<void(const std::string&, const std::string&)> done) {
        const std::int64_t reqId = g_nextSignInId.fetch_add(1);
        {
            std::lock_guard<std::mutex> lk(g_signInMutex);
            g_signInCallbacks[reqId] = std::move(done);
        }
        jobject host = copyHostRef(g_launcherHostObj);
        if (host == nullptr) return;
        ScopedJniEnv scoped;
        if (scoped.env == nullptr) return;
        JNIEnv* e = scoped.env;
        jclass cls = e->GetObjectClass(host);
        if (cls == nullptr) return;
        jmethodID mid = e->GetMethodID(cls, "onBeginSignIn", "(JLjava/lang/String;Ljava/lang/String;)V");
        if (mid != nullptr) {
            jstring jUrl = toJString(e, startUrl);
            jstring jPrefix = toJString(e, redirectPrefix);
            e->CallVoidMethod(host, mid, static_cast<jlong>(reqId), jUrl, jPrefix);
            e->DeleteLocalRef(jUrl);
            e->DeleteLocalRef(jPrefix);
            clearException(e, "onBeginSignIn");
        }
        e->DeleteLocalRef(cls);
    };
    hooks.cancelSignIn = []() {
        callHostVoid(copyHostRef(g_launcherHostObj), "onCancelSignIn");
    };
    hooks.launchClient = [](const std::vector<std::string>& args, const std::string& accessToken, std::string& error) -> bool {
        jobject host = copyHostRef(g_launcherHostObj);
        if (host == nullptr) {
            error = "Android launcher host is not attached.";
            return false;
        }
        ScopedJniEnv scoped;
        if (scoped.env == nullptr) {
            error = "Could not attach JNI thread.";
            return false;
        }
        JNIEnv* e = scoped.env;
        jclass cls = e->GetObjectClass(host);
        if (cls == nullptr) {
            error = "Failed to locate Android launcher host class.";
            return false;
        }
        jmethodID mid = e->GetMethodID(cls, "onLaunchClient", "([Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
        if (mid == nullptr) {
            e->DeleteLocalRef(cls);
            error = "Android host missing onLaunchClient.";
            return false;
        }
        jclass strCls = e->FindClass("java/lang/String");
        jobjectArray jArgs = e->NewObjectArray(static_cast<jsize>(args.size()), strCls, nullptr);
        for (std::size_t i = 0; i < args.size(); ++i) {
            jstring s = toJString(e, args[i]);
            e->SetObjectArrayElement(jArgs, static_cast<jsize>(i), s);
            e->DeleteLocalRef(s);
        }
        jstring jToken = toJString(e, accessToken);
        auto* res = static_cast<jstring>(e->CallObjectMethod(host, mid, jArgs, jToken));
        clearException(e, "onLaunchClient");
        e->DeleteLocalRef(jToken);
        e->DeleteLocalRef(jArgs);
        e->DeleteLocalRef(strCls);
        e->DeleteLocalRef(cls);
        if (res != nullptr) {
            error = fromJString(e, res);
            e->DeleteLocalRef(res);
            return error.empty();
        }
        return true;
    };

    g_app = std::make_unique<launcher::App>(*g_http, std::move(options), std::move(hooks), launcher::Blob{});
    return JNI_TRUE;
}

JNIEXPORT jstring JNICALL Java_com_falcon_launcher_NativeBridge_nativeLauncherHandleMessage(
    JNIEnv* env, jclass, jstring jMessage) {
    const std::string msg = fromJString(env, jMessage);
    std::string reply;
    {
        std::lock_guard<std::mutex> lock(g_launcherMutex);
        if (g_app != nullptr) reply = g_app->handleMessage(msg);
    }
    return toJString(env, reply);
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeLauncherCompleteSignIn(
    JNIEnv* env, jclass, jlong jRequestId, jstring jRedirectedUrl, jstring jError) {
    const std::string url = fromJString(env, jRedirectedUrl);
    const std::string err = fromJString(env, jError);
    std::function<void(const std::string&, const std::string&)> cb;
    {
        std::lock_guard<std::mutex> lock(g_signInMutex);
        auto it = g_signInCallbacks.find(static_cast<std::int64_t>(jRequestId));
        if (it != g_signInCallbacks.end()) {
            cb = std::move(it->second);
            g_signInCallbacks.erase(it);
        }
    }
    if (cb) {
        std::thread([cb = std::move(cb), url, err]() { cb(url, err); }).detach();
    }
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeLauncherNotifyGameExited(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(g_launcherMutex);
    if (g_app != nullptr) g_app->notifyClientExited();
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeLauncherShutdown(JNIEnv* env, jclass) {
    {
        std::lock_guard<std::mutex> lock(g_signInMutex);
        g_signInCallbacks.clear();
    }
    {
        std::lock_guard<std::mutex> lock(g_launcherMutex);
        if (g_app != nullptr) {
            g_app->shutdown();
            g_app.reset();
        }
        g_http.reset();
    }
    {
        std::lock_guard<std::mutex> lock(g_hostMutex);
        if (g_launcherHostObj != nullptr) {
            env->DeleteGlobalRef(g_launcherHostObj);
            g_launcherHostObj = nullptr;
        }
    }
}

// ---- Game Process JNI ---------------------------------------------------------------------------------------------------------------------------------------

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeGameSetSurface(
    JNIEnv* env, jclass, jobject jSurface, jint width, jint height) {
    ANativeWindow* nw = jSurface != nullptr ? ANativeWindow_fromSurface(env, jSurface) : nullptr;
    falcon::android::setNativeWindow(nw, static_cast<int>(width), static_cast<int>(height));
    if (nw != nullptr) ANativeWindow_release(nw);  // android_bridge acquired its own ref
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeGameSetPaused(
    JNIEnv*, jclass, jboolean paused) {
    falcon::android::setAppPaused(paused == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeGameRequestClose(JNIEnv*, jclass) {
    falcon::android::requestClose();
}

JNIEXPORT jint JNICALL Java_com_falcon_launcher_NativeBridge_nativeGameRun(
    JNIEnv* env, jclass, jobjectArray jArgs, jstring jAccessToken) {
    falcon::android::resetGameSession();

    const std::string token = fromJString(env, jAccessToken);
    if (!token.empty()) {
        setenv("FALCON_MC_TOKEN", token.c_str(), 1);
    } else {
        unsetenv("FALCON_MC_TOKEN");
    }

    std::vector<std::string> storage;
    const jsize count = jArgs != nullptr ? env->GetArrayLength(jArgs) : 0;
    storage.reserve(static_cast<std::size_t>(count) + 1);
    for (jsize i = 0; i < count; ++i) {
        auto* item = static_cast<jstring>(env->GetObjectArrayElement(jArgs, i));
        storage.push_back(fromJString(env, item));
        if (item != nullptr) env->DeleteLocalRef(item);
    }
    if (storage.empty()) storage.push_back("Falcon");

    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (std::string& s : storage) argv.push_back(s.data());
    argv.push_back(nullptr);

    return static_cast<jint>(falcon::androidClientMain(static_cast<int>(storage.size()), argv.data()));
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInputKey(
    JNIEnv*, jclass, jint glfwKey, jint action, jint mods) {
    falcon::android::pushKey(static_cast<int>(glfwKey), static_cast<int>(action), static_cast<int>(mods));
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInputChar(
    JNIEnv*, jclass, jint codePoint) {
    if (codePoint > 0) falcon::android::pushChar(static_cast<unsigned int>(codePoint));
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInputMouseButton(
    JNIEnv*, jclass, jint glfwButton, jint action) {
    falcon::android::pushMouseButton(static_cast<int>(glfwButton), static_cast<int>(action));
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInputCursorPos(
    JNIEnv*, jclass, jdouble x, jdouble y) {
    falcon::android::setCursorPosition(static_cast<double>(x), static_cast<double>(y));
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInputCursorDelta(
    JNIEnv*, jclass, jdouble dx, jdouble dy) {
    falcon::android::addCursorDelta(static_cast<double>(dx), static_cast<double>(dy));
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInputScroll(
    JNIEnv*, jclass, jdouble dx, jdouble dy) {
    falcon::android::pushScroll(static_cast<double>(dx), static_cast<double>(dy));
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInputHeldKey(
    JNIEnv*, jclass, jint glfwKey, jboolean down) {
    falcon::android::setHeldKey(static_cast<int>(glfwKey), down == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeInputHeldMouseButton(
    JNIEnv*, jclass, jint glfwButton, jboolean down) {
    falcon::android::setHeldMouseButton(static_cast<int>(glfwButton), down == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_com_falcon_launcher_NativeBridge_nativeOverlayAction(
    JNIEnv* env, jclass, jstring jKind, jstring jArg1, jstring jArg2) {
    falcon::android::pushOverlayAction(
        fromJString(env, jKind),
        fromJString(env, jArg1),
        fromJString(env, jArg2));
}

JNIEXPORT jint JNICALL Java_com_falcon_launcher_NativeBridge_nativeGetFps(
    JNIEnv*, jclass) {
    return static_cast<jint>(falcon::android::liveFps());
}

}  // extern "C"
