#pragma once

#ifdef __ANDROID__

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct ANativeWindow;

namespace falcon::android {

enum class InputEventType {
    Key,
    Char,
    MouseButton,
    Scroll,
    FilesDropped,
};

struct InputEvent {
    InputEventType type = InputEventType::Key;
    int code = 0;       // GLFW key code or mouse button
    int action = 0;     // GLFW_RELEASE=0, GLFW_PRESS=1, GLFW_REPEAT=2
    int mods = 0;       // GLFW_MOD_*
    unsigned int codePoint = 0;
    double xOffset = 0.0;
    double yOffset = 0.0;
    std::vector<std::string> paths;
};

struct HostCallbacks {
    std::function<void(bool captured)> onCursorCaptured;
    std::function<void(bool show)> onSoftKeyboard;
    std::function<std::string()> getClipboardText;
    std::function<void(const std::string& text)> setClipboardText;
    std::function<void(const std::string& title, const std::string& message)> showErrorDialog;
    std::function<void(const std::string& url)> openWebAddress;
    std::function<void(const std::string& path)> openFolder;
    std::function<void(int exitCode, const std::string& error)> onGameFinished;
    std::function<std::vector<unsigned char>(const unsigned char* data, std::size_t size)> decodeImage;
};

// Host setup (called from JNI)
void setHostCallbacks(HostCallbacks callbacks);
void setDataDir(const std::string& path);
[[nodiscard]] std::string dataDir();

// Reset per-game-session state before starting a new Client::run()
void resetGameSession();

// Surface lifecycle (called from Android UI thread via JNI)
void setNativeWindow(ANativeWindow* window, int width, int height);
void resizeNativeWindow(int width, int height);
void destroyNativeWindow();
void setAppPaused(bool paused);
void requestClose();

// Surface queries (called from Falcon game thread)
[[nodiscard]] ANativeWindow* waitForNativeWindow(int& width, int& height);
[[nodiscard]] ANativeWindow* currentNativeWindow(int& width, int& height, std::uint64_t& generation);
[[nodiscard]] bool isPaused();
[[nodiscard]] bool closeRequested();

// Input injection (called from Android UI / touch overlay / hardware input via JNI)
void pushKey(int glfwKey, int action, int mods);
void pushChar(unsigned int codePoint);
void pushMouseButton(int glfwButton, int action);
void pushScroll(double xOffset, double yOffset);
void setCursorPosition(double x, double y);
void addCursorDelta(double dx, double dy);
void setHeldKey(int glfwKey, bool down);
void setHeldMouseButton(int glfwButton, bool down);
void clearAllInput();

// Input consumption (called from falcon::Window on game thread)
void drainEvents(std::vector<InputEvent>& out);
void getCursorPosition(double& x, double& y);
void takeCursorDelta(double& dx, double& dy);
[[nodiscard]] bool isKeyDown(int glfwKey);
[[nodiscard]] bool isMouseButtonDown(int glfwButton);
[[nodiscard]] bool isShiftDown();

// Live in-game Silk Overlay actions (hot-apply shaders, resource packs, worlds, commands, sensitivity, QoL without restart)
struct OverlayAction {
    std::string kind;
    std::string arg1;
    std::string arg2;
};
void pushOverlayAction(const std::string& kind, const std::string& arg1, const std::string& arg2 = "");
void drainOverlayActions(std::vector<OverlayAction>& out);

// Game -> Android UI notifications
void notifyCursorCaptured(bool captured);
void notifySoftKeyboard(bool show);
[[nodiscard]] std::string getClipboardText();
void setClipboardText(const std::string& text);
void showErrorDialog(const std::string& title, const std::string& message);
void openWebAddress(const std::string& url);
void openFolder(const std::string& path);
[[nodiscard]] std::vector<unsigned char> decodeImage(const unsigned char* data, std::size_t size);
void notifyGameFinished(int exitCode, const std::string& error);

// Live FPS readout for the Android in-game overlay
void setLiveFps(int fps);
[[nodiscard]] int liveFps();

}  // namespace falcon::android

#endif  // __ANDROID__
