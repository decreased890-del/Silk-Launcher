#pragma once

#include <atomic>
#include <string>
#include <string_view>

namespace falcon {

// Runtime metadata for the Minecraft: Java Edition versions Silk supports (26.3 and 26.4).
// Defaults match the repository root version.json (26.3: world 5023, protocol 777, resource 97.1, data 121.0).
struct GameVersionInfo {
    const char* name = "26.3";
    int dataVersion = 5023;
    int protocolVersion = 777;
    int resourcePackMajor = 97;
    int resourcePackMinor = 1;
    int dataPackMajor = 121;
    int dataPackMinor = 0;
};

inline constexpr GameVersionInfo kVersion26_3{"26.3", 5023, 777, 97, 1, 121, 0};
inline constexpr GameVersionInfo kVersion26_4{"26.4", 5136, 778, 104, 0, 129, 0};

[[nodiscard]] inline const GameVersionInfo& gameVersionInfoFor(std::string_view version) {
    if (version == "26.4" || version.starts_with("26.4.")) return kVersion26_4;
    return kVersion26_3;
}

namespace detail {
inline std::atomic<int>& activeGameVersionSlot() {
    static std::atomic<int> slot{0};  // 0 = 26.3 (matches version.json), 1 = 26.4
    return slot;
}
}  // namespace detail

inline void setActiveGameVersion(std::string_view version) {
    if (version.find("26.4") != std::string_view::npos) {
        detail::activeGameVersionSlot().store(1, std::memory_order_relaxed);
    } else {
        detail::activeGameVersionSlot().store(0, std::memory_order_relaxed);
    }
}

[[nodiscard]] inline const GameVersionInfo& activeGameVersionInfo() {
    return detail::activeGameVersionSlot().load(std::memory_order_relaxed) == 1 ? kVersion26_4 : kVersion26_3;
}

[[nodiscard]] inline const char* activeGameVersionName() { return activeGameVersionInfo().name; }
[[nodiscard]] inline int activeDataVersion() { return activeGameVersionInfo().dataVersion; }
[[nodiscard]] inline int activeResourcePackFormat() { return activeGameVersionInfo().resourcePackMajor; }
[[nodiscard]] inline int activeResourcePackFormatMinor() { return activeGameVersionInfo().resourcePackMinor; }
[[nodiscard]] inline int activeDataPackFormat() { return activeGameVersionInfo().dataPackMajor; }

}  // namespace falcon
