#ifdef __ANDROID__

#include "falcon/platform/android_bridge.hpp"

#include <android/native_window.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>

namespace falcon::android {
namespace {

struct BridgeState {
    std::mutex callbackMutex;
    HostCallbacks callbacks;
    std::string dataDir;

    std::mutex windowMutex;
    std::condition_variable windowCv;
    ANativeWindow* window = nullptr;
    int width = 1280;
    int height = 720;
    std::uint64_t generation = 0;
    bool paused = false;
    std::atomic<bool> closeFlag{false};

    std::mutex inputMutex;
    std::deque<InputEvent> events;
    std::array<bool, 350> keysDown{};
    std::array<bool, 8> buttonsDown{};
    double cursorX = 0.0;
    double cursorY = 0.0;
    double deltaX = 0.0;
    double deltaY = 0.0;

    std::mutex overlayMutex;
    std::deque<OverlayAction> overlayActions;
    std::atomic<int> liveFps{0};
};

BridgeState& state() {
    static BridgeState s;
    return s;
}

}  // namespace

void setHostCallbacks(HostCallbacks callbacks) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.callbackMutex);
    s.callbacks = std::move(callbacks);
}

void setDataDir(const std::string& path) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.callbackMutex);
    s.dataDir = path;
}

std::string dataDir() {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.callbackMutex);
    return s.dataDir;
}

void resetGameSession() {
    BridgeState& s = state();
    s.closeFlag.store(false);
    {
        std::lock_guard<std::mutex> lock(s.windowMutex);
        s.paused = false;
    }
    clearAllInput();
}

void setNativeWindow(ANativeWindow* window, int width, int height) {
    BridgeState& s = state();
    {
        std::lock_guard<std::mutex> lock(s.windowMutex);
        if (s.window != nullptr && s.window != window) {
            ANativeWindow_release(s.window);
        }
        if (window != nullptr && s.window != window) {
            ANativeWindow_acquire(window);
        }
        s.window = window;
        s.width = std::max(1, width);
        s.height = std::max(1, height);
        ++s.generation;
    }
    s.windowCv.notify_all();
}

void resizeNativeWindow(int width, int height) {
    BridgeState& s = state();
    {
        std::lock_guard<std::mutex> lock(s.windowMutex);
        s.width = std::max(1, width);
        s.height = std::max(1, height);
        ++s.generation;
    }
    s.windowCv.notify_all();
}

void destroyNativeWindow() {
    BridgeState& s = state();
    {
        std::lock_guard<std::mutex> lock(s.windowMutex);
        if (s.window != nullptr) {
            ANativeWindow_release(s.window);
            s.window = nullptr;
        }
        ++s.generation;
    }
    s.windowCv.notify_all();
}

void setAppPaused(bool paused) {
    BridgeState& s = state();
    {
        std::lock_guard<std::mutex> lock(s.windowMutex);
        s.paused = paused;
    }
    if (paused) clearAllInput();
    s.windowCv.notify_all();
}

void requestClose() {
    BridgeState& s = state();
    s.closeFlag.store(true);
    s.windowCv.notify_all();
}

ANativeWindow* waitForNativeWindow(int& width, int& height) {
    BridgeState& s = state();
    std::unique_lock<std::mutex> lock(s.windowMutex);
    s.windowCv.wait(lock, [&] { return s.window != nullptr || s.closeFlag.load(); });
    width = s.width;
    height = s.height;
    return s.window;
}

ANativeWindow* currentNativeWindow(int& width, int& height, std::uint64_t& generation) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.windowMutex);
    width = s.width;
    height = s.height;
    generation = s.generation;
    return s.window;
}

bool isPaused() {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.windowMutex);
    return s.paused;
}

bool closeRequested() { return state().closeFlag.load(); }

void pushKey(int glfwKey, int action, int mods) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    if (glfwKey >= 0 && glfwKey < static_cast<int>(s.keysDown.size())) {
        s.keysDown[static_cast<std::size_t>(glfwKey)] = (action != 0);
    }
    InputEvent ev;
    ev.type = InputEventType::Key;
    ev.code = glfwKey;
    ev.action = action;
    ev.mods = mods;
    s.events.push_back(std::move(ev));
}

void pushChar(unsigned int codePoint) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    InputEvent ev;
    ev.type = InputEventType::Char;
    ev.codePoint = codePoint;
    s.events.push_back(std::move(ev));
}

void pushMouseButton(int glfwButton, int action) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    if (glfwButton >= 0 && glfwButton < static_cast<int>(s.buttonsDown.size())) {
        s.buttonsDown[static_cast<std::size_t>(glfwButton)] = (action != 0);
    }
    InputEvent ev;
    ev.type = InputEventType::MouseButton;
    ev.code = glfwButton;
    ev.action = action;
    s.events.push_back(std::move(ev));
}

void pushScroll(double xOffset, double yOffset) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    InputEvent ev;
    ev.type = InputEventType::Scroll;
    ev.xOffset = xOffset;
    ev.yOffset = yOffset;
    s.events.push_back(std::move(ev));
}

void setCursorPosition(double x, double y) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    s.cursorX = x;
    s.cursorY = y;
}

void addCursorDelta(double dx, double dy) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    s.deltaX += dx;
    s.deltaY += dy;
}

void setHeldKey(int glfwKey, bool down) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    if (glfwKey >= 0 && glfwKey < static_cast<int>(s.keysDown.size())) {
        s.keysDown[static_cast<std::size_t>(glfwKey)] = down;
    }
}

void setHeldMouseButton(int glfwButton, bool down) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    if (glfwButton >= 0 && glfwButton < static_cast<int>(s.buttonsDown.size())) {
        s.buttonsDown[static_cast<std::size_t>(glfwButton)] = down;
    }
}

void clearAllInput() {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    s.events.clear();
    s.keysDown.fill(false);
    s.buttonsDown.fill(false);
    s.deltaX = 0.0;
    s.deltaY = 0.0;
}

void pushOverlayAction(const std::string& kind, const std::string& arg1, const std::string& arg2) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.overlayMutex);
    s.overlayActions.push_back(OverlayAction{kind, arg1, arg2});
}

void drainOverlayActions(std::vector<OverlayAction>& out) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.overlayMutex);
    while (!s.overlayActions.empty()) {
        out.push_back(std::move(s.overlayActions.front()));
        s.overlayActions.pop_front();
    }
}

void drainEvents(std::vector<InputEvent>& out) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    out.clear();
    out.reserve(s.events.size());
    while (!s.events.empty()) {
        out.push_back(std::move(s.events.front()));
        s.events.pop_front();
    }
}

void getCursorPosition(double& x, double& y) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    x = s.cursorX;
    y = s.cursorY;
}

void takeCursorDelta(double& dx, double& dy) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    dx = s.deltaX;
    dy = s.deltaY;
    s.deltaX = 0.0;
    s.deltaY = 0.0;
}

bool isKeyDown(int glfwKey) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    return glfwKey >= 0 && glfwKey < static_cast<int>(s.keysDown.size()) && s.keysDown[static_cast<std::size_t>(glfwKey)];
}

bool isMouseButtonDown(int glfwButton) {
    BridgeState& s = state();
    std::lock_guard<std::mutex> lock(s.inputMutex);
    return glfwButton >= 0 && glfwButton < static_cast<int>(s.buttonsDown.size()) && s.buttonsDown[static_cast<std::size_t>(glfwButton)];
}

bool isShiftDown() {
    return isKeyDown(340) || isKeyDown(344);  // GLFW_KEY_LEFT_SHIFT / RIGHT_SHIFT
}

void notifyCursorCaptured(bool captured) {
    std::function<void(bool)> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.onCursorCaptured;
    }
    if (fn) fn(captured);
}

void notifySoftKeyboard(bool show) {
    std::function<void(bool)> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.onSoftKeyboard;
    }
    if (fn) fn(show);
}

std::string getClipboardText() {
    std::function<std::string()> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.getClipboardText;
    }
    return fn ? fn() : std::string();
}

void setClipboardText(const std::string& text) {
    std::function<void(const std::string&)> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.setClipboardText;
    }
    if (fn) fn(text);
}

void showErrorDialog(const std::string& title, const std::string& message) {
    std::function<void(const std::string&, const std::string&)> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.showErrorDialog;
    }
    if (fn) fn(title, message);
}

void openWebAddress(const std::string& url) {
    std::function<void(const std::string&)> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.openWebAddress;
    }
    if (fn) fn(url);
}

void openFolder(const std::string& path) {
    std::function<void(const std::string&)> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.openFolder;
    }
    if (fn) fn(path);
}

std::vector<unsigned char> decodeImage(const unsigned char* data, std::size_t size) {
    std::function<std::vector<unsigned char>(const unsigned char*, std::size_t)> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.decodeImage;
    }
    return (fn && data != nullptr && size > 0) ? fn(data, size) : std::vector<unsigned char>{};
}

void notifyGameFinished(int exitCode, const std::string& error) {
    std::function<void(int, const std::string&)> fn;
    {
        std::lock_guard<std::mutex> lock(state().callbackMutex);
        fn = state().callbacks.onGameFinished;
    }
    if (fn) fn(exitCode, error);
}

void setLiveFps(int fps) {
    state().liveFps.store(std::max(0, fps), std::memory_order_relaxed);
}

int liveFps() {
    return state().liveFps.load(std::memory_order_relaxed);
}

}  // namespace falcon::android

#endif  // __ANDROID__
