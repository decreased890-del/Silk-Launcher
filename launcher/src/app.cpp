#include "app.hpp"

#include "falcon/game_version.hpp"

#include "falcon/platform/dirs.hpp"
#include "falcon/shaderpacks/shader_packs.hpp"
#include "falcon/mods/mod_info.hpp"
#include "falcon/util/options_file.hpp"
#include "avatar.hpp"
#include "secure_store.hpp"
#include "util.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <signal.h>
#ifndef __ANDROID__
#include <spawn.h>
#endif
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

extern char** environ;
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <vector>

#ifndef FALCON_LAUNCHER_VERSION
#define FALCON_LAUNCHER_VERSION "0.0.0"
#endif
// The publisher named when the launcher is built (-DFALCON_LAUNCHER_PUBLISHER=...): the client's signature must then be from it. Empty (the default,
// and every build made before a certificate exists) means any valid signature is accepted, and an unsigned client is reported and allowed.
#ifndef FALCON_LAUNCHER_PUBLISHER
#define FALCON_LAUNCHER_PUBLISHER ""
#endif

namespace launcher {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

#ifdef _WIN32
std::string clipboardText() {
    std::string out;
    if (!OpenClipboard(nullptr)) return out;
    if (const HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* text = static_cast<const wchar_t*>(GlobalLock(data))) {
            out = narrow(std::wstring(text, wcsnlen(text, 8192)));
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    while (!out.empty() && static_cast<unsigned char>(out.back()) <= ' ') out.pop_back();
    return out;
}
#endif

constexpr int kSetupVersion = 1;  // raise it when setup does something new: it then runs again once


json errorJson(const Error& e) { return json{{"code", e.code}, {"message", e.message}}; }

json stepJson(const char* id, const char* label) { return json{{"id", id}, {"label", label}, {"status", "pending"}, {"detail", ""}}; }

// How long a full check of the account is good for (the token refreshed, and the entitlements and the profile read from Microsoft): a start inside that window goes straight
// on. The check used to be made on every start, which is what made starting the game slow; the client is still given a fresh token, which it needs for its own check.
constexpr std::int64_t kAccountCheckSeconds = 24 * 60 * 60;

std::int64_t nowSeconds() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

// What the launcher keeps between starts (legacy account.bin + multi-account accounts.bin, encrypted):
// supports multiple Microsoft, Ely.by, and Offline accounts simultaneously.
struct SavedSignIn {
    std::string refresh;
    std::string access;            // for api.minecraftservices.com or authserver.ely.by, what the client is given
    std::int64_t accessAt = 0;     // when it was issued (seconds since the epoch)
    std::int64_t accessLife = 0;   // how long it lasts
    bool offline = false;
    std::string offlineName;
    std::string offlineUuid;
};

struct StoredAccount {
    std::string id;           // "microsoft:<uuid>" | "elyby:<uuid>" | "offline:<lower_name>"
    std::string type;         // "microsoft" | "elyby" | "offline"
    std::string name;
    std::string uuid;         // 32 hex digits, no dashes
    std::string avatar;       // data:image/png;base64,...
    bool owns = true;
    bool hasProfile = true;
    std::string refresh;      // Microsoft refresh token
    std::string access;       // Microsoft or Ely.by access token
    std::string clientToken;  // Ely.by client token
    std::int64_t accessAt = 0;
    std::int64_t accessLife = 0;
    std::int64_t checkedAt = 0;
};

struct AccountVault {
    std::string activeId;
    std::vector<StoredAccount> accounts;

    StoredAccount* find(const std::string& id) {
        for (StoredAccount& a : accounts) {
            if (a.id == id) return &a;
        }
        return nullptr;
    }
    const StoredAccount* find(const std::string& id) const {
        for (const StoredAccount& a : accounts) {
            if (a.id == id) return &a;
        }
        return nullptr;
    }
    StoredAccount* active() { return find(activeId); }
    const StoredAccount* active() const { return find(activeId); }
    void upsert(StoredAccount acc, bool makeActive = true) {
        if (StoredAccount* existing = find(acc.id)) {
            if (acc.avatar.empty()) acc.avatar = existing->avatar;
            *existing = std::move(acc);
        } else {
            accounts.push_back(std::move(acc));
        }
        if (makeActive) activeId = accounts.back().id;
    }
    void upsertAndActivate(StoredAccount acc) {
        const std::string id = acc.id;
        if (StoredAccount* existing = find(id)) {
            if (acc.avatar.empty()) acc.avatar = existing->avatar;
            *existing = std::move(acc);
        } else {
            accounts.push_back(std::move(acc));
        }
        activeId = id;
    }
    bool remove(const std::string& id) {
        const auto it = std::find_if(accounts.begin(), accounts.end(), [&](const StoredAccount& a) { return a.id == id; });
        if (it == accounts.end()) return false;
        accounts.erase(it);
        if (activeId == id) activeId = accounts.empty() ? std::string() : accounts.front().id;
        return true;
    }
};

std::string lowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string accountIdOf(const std::string& type, const std::string& uuid, const std::string& name) {
    if (type == "offline") return "offline:" + lowerAscii(name);
    return type + ":" + (uuid.empty() ? lowerAscii(name) : lowerAscii(uuid));
}

// The access token is renewed this long before it runs out, so the client is never handed one with seconds left.
constexpr std::int64_t kAccessTokenMarginSeconds = 10 * 60;

// Standard Minecraft Java Edition offline UUID: UUID.nameUUIDFromBytes(("OfflinePlayer:" + name).getBytes(UTF_8)) (RFC 4122 v3, MD5).
std::string offlineUuidFor(const std::string& name) {
    const std::string input = "OfflinePlayer:" + name;
    static constexpr std::uint32_t kShift[64] = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
    };
    static constexpr std::uint32_t kTable[64] = {
        0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
        0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
        0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
        0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
        0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
        0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
        0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
        0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u, 0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
    };
    std::vector<std::uint8_t> msg(input.begin(), input.end());
    const std::uint64_t bitLen = static_cast<std::uint64_t>(msg.size()) * 8u;
    msg.push_back(0x80u);
    while ((msg.size() % 64u) != 56u) msg.push_back(0u);
    for (int i = 0; i < 8; ++i) msg.push_back(static_cast<std::uint8_t>((bitLen >> (i * 8)) & 0xffu));

    std::uint32_t a0 = 0x67452301u, b0 = 0xefcdab89u, c0 = 0x98badcfeu, d0 = 0x10325476u;
    for (std::size_t off = 0; off < msg.size(); off += 64u) {
        std::uint32_t m[16];
        for (int i = 0; i < 16; ++i) {
            const std::size_t p = off + static_cast<std::size_t>(i) * 4u;
            m[i] = static_cast<std::uint32_t>(msg[p]) | (static_cast<std::uint32_t>(msg[p + 1]) << 8) |
                   (static_cast<std::uint32_t>(msg[p + 2]) << 16) | (static_cast<std::uint32_t>(msg[p + 3]) << 24);
        }
        std::uint32_t a = a0, b = b0, c = c0, d = d0;
        for (int i = 0; i < 64; ++i) {
            std::uint32_t f = 0, g = 0;
            if (i < 16) {
                f = (b & c) | ((~b) & d);
                g = static_cast<std::uint32_t>(i);
            } else if (i < 32) {
                f = (d & b) | ((~d) & c);
                g = static_cast<std::uint32_t>((5 * i + 1) % 16);
            } else if (i < 48) {
                f = b ^ c ^ d;
                g = static_cast<std::uint32_t>((3 * i + 5) % 16);
            } else {
                f = c ^ (b | (~d));
                g = static_cast<std::uint32_t>((7 * i) % 16);
            }
            const std::uint32_t sum = a + f + kTable[i] + m[g];
            const std::uint32_t rot = (sum << kShift[i]) | (sum >> (32u - kShift[i]));
            a = d;
            d = c;
            c = b;
            b += rot;
        }
        a0 += a;
        b0 += b;
        c0 += c;
        d0 += d;
    }

    std::uint8_t digest[16];
    const std::uint32_t state[4] = {a0, b0, c0, d0};
    for (int i = 0; i < 4; ++i) {
        digest[i * 4 + 0] = static_cast<std::uint8_t>(state[i] & 0xffu);
        digest[i * 4 + 1] = static_cast<std::uint8_t>((state[i] >> 8) & 0xffu);
        digest[i * 4 + 2] = static_cast<std::uint8_t>((state[i] >> 16) & 0xffu);
        digest[i * 4 + 3] = static_cast<std::uint8_t>((state[i] >> 24) & 0xffu);
    }
    digest[6] = static_cast<std::uint8_t>((digest[6] & 0x0fu) | 0x30u);  // UUID v3
    digest[8] = static_cast<std::uint8_t>((digest[8] & 0x3fu) | 0x80u);  // RFC 4122 variant

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(32, '0');
    for (int i = 0; i < 16; ++i) {
        out[static_cast<std::size_t>(i * 2)] = kHex[(digest[i] >> 4) & 0xfu];
        out[static_cast<std::size_t>(i * 2 + 1)] = kHex[digest[i] & 0xfu];
    }
    return out;
}

bool validOfflineName(const std::string& name) {
    if (name.empty() || name.size() > 16) return false;
    for (const unsigned char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

SavedSignIn readSignIn(const std::filesystem::path& file) {
    SavedSignIn out;
    const auto text = unprotectFromFile(file);
    if (!text) return out;
    const json j = json::parse(*text, nullptr, false);
    if (j.is_object() && (j.contains("refresh") || j.value("offline", false))) {
        out.refresh = j.value("refresh", std::string());
        out.access = j.value("access", std::string());
        out.accessAt = j.value("accessAt", static_cast<std::int64_t>(0));
        out.accessLife = j.value("accessLife", static_cast<std::int64_t>(0));
        out.offline = j.value("offline", false);
        out.offlineName = j.value("offlineName", std::string());
        out.offlineUuid = j.value("offlineUuid", std::string());
        return out;
    }
    out.refresh = *text;  // (an older file: the refresh token alone)
    return out;
}

void writeSignIn(const std::filesystem::path& file, const SavedSignIn& signIn) {
    const json j{{"refresh", signIn.refresh},       {"access", signIn.access},
                 {"accessAt", signIn.accessAt},     {"accessLife", signIn.accessLife},
                 {"offline", signIn.offline},       {"offlineName", signIn.offlineName},
                 {"offlineUuid", signIn.offlineUuid}};
    protectToFile(file, j.dump());
}

bool accessStillGood(const SavedSignIn& signIn) {
    return !signIn.access.empty() && signIn.accessLife > 0 && nowSeconds() < signIn.accessAt + signIn.accessLife - kAccessTokenMarginSeconds;
}

// The account the last full check found, while that check is still fresh: what the home screen shows and what a launch goes with.
bool freshAccount(const json& config, json& account) {
    if (!config.contains("accountCheck") || !config["accountCheck"].is_object()) return false;
    const json& cached = config["accountCheck"];
    if (!cached.value("owns", false) || !cached.value("hasProfile", false)) return false;
    if (nowSeconds() - cached.value("at", static_cast<std::int64_t>(0)) > kAccountCheckSeconds) return false;
    account = json{{"name", cached.value("name", std::string())}, {"uuid", cached.value("uuid", std::string())}, {"owns", true}, {"hasProfile", true},
                   {"offline", cached.value("offline", false)}, {"avatar", cached.value("avatar", std::string())}};
    return !account["name"].get<std::string>().empty();
}

json accountJson(const MinecraftAccount& a, const std::string& avatar, bool offline = false, const std::string& type = "") {
    const std::string t = !type.empty() ? type : (offline ? "offline" : "microsoft");
    return json{{"id", accountIdOf(t, a.uuid, a.name)}, {"type", t}, {"name", a.name}, {"uuid", a.uuid},
                {"owns", a.ownsGame}, {"hasProfile", a.hasProfile}, {"offline", offline}, {"avatar", avatar}};
}

json offlineAccountJson(const std::string& name, const std::string& uuid, const std::string& avatar) {
    return json{{"id", accountIdOf("offline", uuid, name)}, {"type", "offline"}, {"name", name}, {"uuid", uuid},
                {"owns", true}, {"hasProfile", true}, {"offline", true}, {"avatar", avatar}};
}

json storedAccountJson(const StoredAccount& a) {
    return json{{"id", a.id}, {"type", a.type}, {"name", a.name}, {"uuid", a.uuid},
                {"owns", a.owns}, {"hasProfile", a.hasProfile}, {"offline", a.type == "offline"}, {"avatar", a.avatar}};
}

json vaultAccountsJson(const AccountVault& vault) {
    json arr = json::array();
    for (const StoredAccount& a : vault.accounts) {
        json item = storedAccountJson(a);
        item["active"] = (a.id == vault.activeId);
        arr.push_back(std::move(item));
    }
    return arr;
}

AccountVault readVault(const std::filesystem::path& vaultFile, const std::filesystem::path& legacyFile, const json& config) {
    AccountVault vault;
    if (const auto text = unprotectFromFile(vaultFile)) {
        const json j = json::parse(*text, nullptr, false);
        if (j.is_object() && j.contains("accounts") && j["accounts"].is_array()) {
            vault.activeId = j.value("activeId", std::string());
            for (const json& item : j["accounts"]) {
                if (!item.is_object()) continue;
                StoredAccount a;
                a.type = item.value("type", std::string("offline"));
                a.name = item.value("name", std::string());
                a.uuid = item.value("uuid", std::string());
                a.id = item.value("id", accountIdOf(a.type, a.uuid, a.name));
                a.avatar = item.value("avatar", std::string());
                a.owns = item.value("owns", true);
                a.hasProfile = item.value("hasProfile", true);
                a.refresh = item.value("refresh", std::string());
                a.access = item.value("access", std::string());
                a.clientToken = item.value("clientToken", std::string());
                a.accessAt = item.value("accessAt", static_cast<std::int64_t>(0));
                a.accessLife = item.value("accessLife", static_cast<std::int64_t>(0));
                a.checkedAt = item.value("checkedAt", static_cast<std::int64_t>(0));
                if (!a.id.empty()) vault.accounts.push_back(std::move(a));
            }
            if (!vault.accounts.empty() && vault.active() == nullptr) vault.activeId = vault.accounts.front().id;
            return vault;
        }
    }
    // One-time migration from legacy single-account account.bin
    const SavedSignIn legacy = readSignIn(legacyFile);
    if (legacy.offline && !legacy.offlineName.empty()) {
        StoredAccount a;
        a.type = "offline";
        a.name = legacy.offlineName;
        a.uuid = legacy.offlineUuid.empty() ? offlineUuidFor(legacy.offlineName) : legacy.offlineUuid;
        a.id = accountIdOf("offline", a.uuid, a.name);
        a.owns = true;
        a.hasProfile = true;
        vault.upsertAndActivate(std::move(a));
    } else if (!legacy.refresh.empty()) {
        StoredAccount a;
        a.type = "microsoft";
        if (config.contains("accountCheck") && config["accountCheck"].is_object()) {
            const json& c = config["accountCheck"];
            a.name = c.value("name", std::string());
            a.uuid = c.value("uuid", std::string());
            a.avatar = c.value("avatar", std::string());
            a.owns = c.value("owns", true);
            a.hasProfile = c.value("hasProfile", !a.name.empty());
            a.checkedAt = c.value("at", static_cast<std::int64_t>(0));
        }
        a.id = accountIdOf("microsoft", a.uuid, a.name.empty() ? "default" : a.name);
        a.refresh = legacy.refresh;
        a.access = legacy.access;
        a.accessAt = legacy.accessAt;
        a.accessLife = legacy.accessLife;
        vault.upsertAndActivate(std::move(a));
    }
    return vault;
}

void writeVault(const std::filesystem::path& vaultFile, const AccountVault& vault) {
    json arr = json::array();
    for (const StoredAccount& a : vault.accounts) {
        arr.push_back(json{{"id", a.id},
                           {"type", a.type},
                           {"name", a.name},
                           {"uuid", a.uuid},
                           {"avatar", a.avatar},
                           {"owns", a.owns},
                           {"hasProfile", a.hasProfile},
                           {"refresh", a.refresh},
                           {"access", a.access},
                           {"clientToken", a.clientToken},
                           {"accessAt", a.accessAt},
                           {"accessLife", a.accessLife},
                           {"checkedAt", a.checkedAt}});
    }
    protectToFile(vaultFile, json{{"activeId", vault.activeId}, {"accounts", std::move(arr)}}.dump());
}

// The demo mode's pretend player: a small blocky face, so the UI can be worked on and photographed without an account.
std::string mockAvatar() {
    static const std::string cached = [] {
        const unsigned char palette[][4] = {{70, 43, 26, 255}, {96, 60, 35, 255}, {198, 134, 98, 255}, {176, 114, 82, 255},
                                            {250, 250, 250, 255}, {64, 60, 150, 255}, {120, 70, 60, 255}, {94, 58, 40, 255}};
        enum { H, h, S, s, W, B, M, D };
        const int face[8][8] = {{H, h, H, H, H, H, h, H}, {H, H, H, h, H, H, H, H}, {H, S, S, S, S, S, S, H}, {S, S, S, S, S, S, S, S},
                                {S, W, B, S, S, B, W, S}, {S, S, S, s, s, S, S, S}, {S, D, M, M, M, M, D, S}, {S, D, D, D, D, D, D, S}};
        unsigned char rgba[8 * 8 * 4];
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) std::copy(palette[face[y][x]], palette[face[y][x]] + 4, rgba + (y * 8 + x) * 4);
        }
        return avatarFromFace(rgba);
    }();
    return cached;
}

std::string dump(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }

std::string stringParam(const json& params, const char* key) {
    if (params.is_object() && params.contains(key) && params[key].is_string()) return params[key].get<std::string>();
    return {};
}

#ifdef _WIN32
// "a" "b c" -> "a" "b c" quoted for CreateProcess.
std::wstring quoteArg(const std::wstring& arg) {
    std::wstring out = L"\"";
    for (const wchar_t c : arg) {
        if (c == L'"') out += L'\\';
        out += c;
    }
    return out + L"\"";
}

constexpr const char* kPlatform = "windows";
constexpr const char* kRuntimeStep = "Checking the web runtime";
constexpr const char* kShortcutStep = "Adding a Start menu shortcut";
constexpr const char* kRuntimeDone = "Microsoft Edge WebView2 is installed";
#elif defined(__APPLE__)
constexpr const char* kPlatform = "macos";
constexpr const char* kRuntimeStep = "Checking the web view";
constexpr const char* kShortcutStep = "Preparing the launcher";
constexpr const char* kRuntimeDone = "WKWebView is available";
#elif defined(__ANDROID__)
constexpr const char* kPlatform = "android";
constexpr const char* kRuntimeStep = "Checking Android WebView";
constexpr const char* kShortcutStep = "Preparing the launcher";
constexpr const char* kRuntimeDone = "Android System WebView is available";
#else
constexpr const char* kPlatform = "linux";
constexpr const char* kRuntimeStep = "Checking the web view";
constexpr const char* kShortcutStep = "Adding an application menu entry";
constexpr const char* kRuntimeDone = "WebKitGTK is installed";
#endif

// The client's log for the Logs tab (the game writes it, see docs/LOGS.md in the repository): latest.log while a run is in progress, else the newest log of a run that ended, which
// is named by the time it started (2026-11-17_22-40-57.log; -crash and -unclean when it did not end cleanly). The launcher's own log (launcher.log) and the crash reports are not it.
fs::path clientLogFile() {
    const fs::path dir = dataRoot() / "logs";
    std::error_code ec;
    if (fs::exists(dir / "latest.log", ec)) return dir / "latest.log";
    fs::path best;
    std::string bestName;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        const std::string name = narrow(entry.path().filename().wstring());
        const bool dated = name.size() >= 23 && name.compare(name.size() - 4, 4, ".log") == 0 && name[4] == '-' && name[7] == '-' && name[10] == '_' && name[13] == '-' && name[16] == '-' &&
                           name[0] >= '0' && name[0] <= '9';
        if (dated && name > bestName) {
            bestName = name;
            best = entry.path();
        }
    }
    return best;
}

}  // namespace

App::App(HttpClient& http, AppOptions options, AppHooks hooks, Blob bundledClient)
    : http_(http), options_(std::move(options)), hooks_(std::move(hooks)), client_(bundledClient), auth_(http, options_.clientId), files_(http, dataRoot() / "game", options_.tables), modrinth_(http) {
    const bool mock = options_.mock || !options_.mockState.empty();
    if (!mock) {
        // Restore persisted Minecraft version selection (26.3 or 26.4; migrate any legacy selection to 26.3).
        std::ifstream vf(dataRoot() / "game_version.txt");
        std::string savedVer;
        if (vf && std::getline(vf, savedVer)) {
            while (!savedVer.empty() && (savedVer.back() == '\r' || savedVer.back() == '\n' || savedVer.back() == ' ')) savedVer.pop_back();
            if (savedVer == "26.3" || savedVer == "26.4") {
                options_.gameVersion = savedVer;
            } else {
                options_.gameVersion = "26.3";
                std::ofstream resetVf(dataRoot() / "game_version.txt", std::ios::trunc);
                if (resetVf) resetVf << "26.3\n";
            }
        }
    }
    // The shader pack the client last had on (it keeps the choice in falcon_options.txt). Read now so the
    // Shaders tab starts on the truth instead of showing every installed pack as enabled.
    std::string enabledShader;
    if (!mock) {
        const falcon::OptionsFile gameOptions = falcon::OptionsFile::load(clientGameDir() / "falcon_options.txt");
        enabledShader = gameOptions.getString("shaderPack");
    }
    state_ = json{{"phase", "boot"},
                  {"app", {{"version", FALCON_LAUNCHER_VERSION}, {"mock", mock}, {"gameVersion", options_.gameVersion}, {"clientBundled",
#ifdef __ANDROID__
                                                                                                                                      true
#else
                                                                                                                                      !client_.empty()
#endif
                                                                                                                                     }, {"gameDir", narrow(files_.versionDir(options_.gameVersion).wstring())}, {"platform", kPlatform}}},
                  {"setup", {{"steps", json::array()}, {"error", nullptr}}},
                  {"auth", {{"configured", auth_.configured() || mock}, {"status", "signedOut"}, {"message", ""}, {"error", nullptr}}},
                  {"account", nullptr},
                  {"accounts", json::array()},
                  {"game", {{"status", "unknown"}, {"phase", ""}, {"label", ""}, {"done", 0}, {"total", 0}, {"error", nullptr}, {"version", options_.gameVersion}, {"data", mock || usableGameData().has_value()}}},
                  {"settings", {{"keepOpen", true}, {"autoUpdate", true}, {"fullscreen", false}, {"vsync", true}}},
                  {"mods", {{"dir", narrow(modsDir().wstring())}, {"gameVersion", options_.gameVersion}, {"installed", json::object()}, {"busy", json::object()}, {"blocked", json::array()}}},
                  {"shaders", {{"dir", narrow(shaderpacksDir().wstring())}, {"gameVersion", options_.gameVersion}, {"installed", json::object()}, {"busy", json::object()}, {"enabled", enabledShader}}}};
}

App::~App() { shutdown(); }

void App::notifyClientExited() {
    {
        std::lock_guard<std::mutex> lock(clientExitMutex_);
        clientRunning_ = false;
    }
    clientExitCv_.notify_all();
}

void App::shutdown() {
    stopping_ = true;
    cancel_ = true;
    modsCancel_ = true;
    {
        std::lock_guard<std::mutex> lock(clientExitMutex_);
        clientRunning_ = false;
    }
    clientExitCv_.notify_all();
    {
        std::lock_guard<std::mutex> lock(modsMutex_);
        modsStop_ = true;
    }
    modsWake_.notify_all();
    if (modsThread_.joinable()) modsThread_.join();
    if (job_.joinable()) job_.join();
}

void App::waitIdle() {
    while (busy_.load() || modsPending_.load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (job_.joinable()) job_.join();
}

std::string App::stateJson() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dump(state_);
}

void App::mutate(const std::function<void(json&)>& change) {
    std::string text;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        change(state_);
        text = dump(state_);
    }
    if (hooks_.emit) hooks_.emit("{\"event\":\"state\",\"state\":" + text + "}");
}

void App::setStep(const std::string& id, const std::string& status, const std::string& detail) {
    mutate([&](json& s) {
        for (json& step : s["setup"]["steps"]) {
            if (step["id"] == id) {
                step["status"] = status;
                step["detail"] = detail;
            }
        }
    });
}

void App::setAuthError(const Error& error) {
    logLine("sign-in problem: " + error.code + ": " + error.message);
    mutate([&](json& s) {
        s["phase"] = "signin";
        s["auth"]["status"] = "signedOut";
        s["auth"]["message"] = "";
        s["auth"]["error"] = errorJson(error);
    });
}

void App::setGameError(const Error& error) {
    logLine("game problem: " + error.code + ": " + error.message);
    const std::string idle = gameIdleStatus();
    mutate([&](json& s) {
        s["game"]["status"] = idle;
        s["game"]["error"] = errorJson(error);
    });
}

void App::setGameProgress(const std::string& status, const InstallProgress& p) {
    mutate([&](json& s) {
        s["game"]["status"] = status;
        s["game"]["phase"] = p.phase;
        s["game"]["label"] = p.label;
        s["game"]["done"] = p.done;
        s["game"]["total"] = p.total;
        s["game"]["error"] = nullptr;
    });
}

std::string App::gameIdleStatus() const { return files_.isInstalled(options_.gameVersion) ? "ready" : "missing"; }

std::optional<fs::path> App::usableGameData() const {
    if (const auto own = files_.findGameData(options_.gameVersion)) return own;
    return files_.findOtherGameData(options_.gameVersion);
}

fs::path App::accountFile() const { return dataRoot() / "account.bin"; }

fs::path App::accountsFile() const { return dataRoot() / "accounts.bin"; }

void App::syncAccountsState(json& s, const std::string& activeId, const json& activeAccountJson) {
    if (options_.mock) {
        if (!s.contains("accounts") || !s["accounts"].is_array()) s["accounts"] = json::array();
        if (activeAccountJson.is_object()) {
            bool found = false;
            for (json& item : s["accounts"]) {
                const bool match = item.value("id", std::string()) == activeId;
                item["active"] = match;
                if (match) {
                    item = activeAccountJson;
                    item["active"] = true;
                    found = true;
                }
            }
            if (!found) {
                json added = activeAccountJson;
                added["active"] = true;
                s["accounts"].push_back(std::move(added));
            }
        }
        return;
    }
    const AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
    s["accounts"] = vaultAccountsJson(vault);
}

json App::loadConfig() {
    std::string text;
    if (readFile(dataRoot() / "launcher.json", text)) {
        json j = json::parse(text, nullptr, false);
        if (j.is_object()) return j;
    }
    return json::object();
}

bool App::autoUpdate() {
    const json config = loadConfig();
    return !config.contains("autoUpdate") || config["autoUpdate"] != false;
}

bool App::saveConfig(const json& config) const { return writeFileAtomic(dataRoot() / "launcher.json", dump(config)); }

bool App::sleepUnlessCancelled(int milliseconds) {
    for (int waited = 0; waited < milliseconds; waited += 100) {
        if (cancel_.load() || stopping_.load()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min(100, milliseconds - waited)));
    }
    return !(cancel_.load() || stopping_.load());
}

bool App::startJob(const char* name, std::function<void()> fn) {
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true)) return false;
    if (job_.joinable()) job_.join();
    cancel_ = false;
    job_ = std::thread([this, name = std::string(name), fn = std::move(fn)] {
        try {
            fn();
        } catch (const std::exception& e) {
            logLine("job '" + name + "' failed: " + e.what());
        }
        busy_ = false;
    });
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------------
// Messages from the UI
// ---------------------------------------------------------------------------------------------------------------------------

std::string App::handleMessage(const std::string& message) {
    const json request = json::parse(message, nullptr, false);
    if (request.is_discarded() || !request.is_object()) return dump(json{{"id", nullptr}, {"ok", false}, {"error", {{"code", "bad_message"}, {"message", "not JSON"}}}});
    const json id = request.contains("id") ? request["id"] : json(nullptr);
    const std::string method = request.contains("method") && request["method"].is_string() ? request["method"].get<std::string>() : std::string();
    const json params = request.contains("params") ? request["params"] : json::object();
    const auto ok = [&](json result = json::object()) { return dump(json{{"id", id}, {"ok", true}, {"result", std::move(result)}}); };
    const auto fail = [&](const char* code, const std::string& text) { return dump(json{{"id", id}, {"ok", false}, {"error", {{"code", code}, {"message", text}}}}); };

    if (method == "uiReady") {
        uiReady();
        return ok();
    }
    if (method == "getState") return ok(json::parse(stateJson()));
    if (method == "signIn") {
        if (!startJob("signin", [this] { options_.mock ? mockJob("signIn") : signInJob(); })) return fail("busy", "Something else is in progress.");
        return ok();
    }
    if (method == "signInElyBy") {
        std::string username = stringParam(params, "username");
        const std::string password = stringParam(params, "password");
        std::string totp = stringParam(params, "totp");
        while (!username.empty() && static_cast<unsigned char>(username.front()) <= ' ') username.erase(username.begin());
        while (!username.empty() && static_cast<unsigned char>(username.back()) <= ' ') username.pop_back();
        while (!totp.empty() && static_cast<unsigned char>(totp.front()) <= ' ') totp.erase(totp.begin());
        while (!totp.empty() && static_cast<unsigned char>(totp.back()) <= ' ') totp.pop_back();
        if (username.empty() || password.empty()) {
            return fail("invalid_credentials", "Enter your Ely.by email or username and password.");
        }
        if (!startJob("elyby", [this, id, username, password, totp] { signInElyByJob(id, username, password, totp); })) {
            return fail("busy", "Something else is in progress.");
        }
        return {};
    }
    if (method == "signInOffline") {
        std::string username = stringParam(params, "username");
        while (!username.empty() && static_cast<unsigned char>(username.front()) <= ' ') username.erase(username.begin());
        while (!username.empty() && static_cast<unsigned char>(username.back()) <= ' ') username.pop_back();
        if (username.empty()) username = "Player";
        if (!validOfflineName(username)) {
            return fail("bad_username", "Player name must be 1 to 16 characters using only letters, numbers, and underscores.");
        }
        cancel_ = true;
        if (hooks_.cancelSignIn) hooks_.cancelSignIn();
        const std::string uuid = offlineUuidFor(username);
        const std::string accId = accountIdOf("offline", uuid, username);
        const std::string av = mockAvatar();
        if (!options_.mock) {
            AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
            StoredAccount a;
            a.id = accId;
            a.type = "offline";
            a.name = username;
            a.uuid = uuid;
            a.avatar = av;
            a.owns = true;
            a.hasProfile = true;
            vault.upsertAndActivate(std::move(a));
            writeVault(accountsFile(), vault);
            SavedSignIn legacy;
            legacy.offline = true;
            legacy.offlineName = username;
            legacy.offlineUuid = uuid;
            writeSignIn(accountFile(), legacy);
        }
        const std::string idle = options_.mock ? "ready" : gameIdleStatus();
        const bool dataFound = options_.mock || usableGameData().has_value();
        const json activeJson = offlineAccountJson(username, uuid, av);
        logLine("signed in offline as '" + username + "' (" + uuid + ")");
        mutate([&](json& s) {
            avatar_ = av;
            s["phase"] = "home";
            s["auth"]["status"] = "signedIn";
            s["auth"]["message"] = "";
            s["auth"]["error"] = nullptr;
            s["account"] = activeJson;
            syncAccountsState(s, accId, activeJson);
            s["game"]["status"] = idle;
            s["game"]["data"] = dataFound;
            s["game"]["error"] = nullptr;
        });
        return ok();
    }
    if (method == "switchAccount") {
        const std::string targetId = stringParam(params, "id");
        if (targetId.empty()) return fail("bad_account", "No account id specified.");
        if (options_.mock) {
            bool switched = false;
            mutate([&](json& s) {
                for (json& item : s["accounts"]) {
                    const bool match = item.value("id", std::string()) == targetId;
                    item["active"] = match;
                    if (match) {
                        json active = item;
                        active.erase("active");
                        s["account"] = active;
                        s["phase"] = "home";
                        switched = true;
                    }
                }
            });
            return switched ? ok() : fail("not_found", "Account not found.");
        }
        AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
        StoredAccount* target = vault.find(targetId);
        if (target == nullptr) return fail("not_found", "Account not found.");
        vault.activeId = target->id;
        writeVault(accountsFile(), vault);
        const std::string idle = gameIdleStatus();
        const bool dataFound = usableGameData().has_value();
        const json activeJson = storedAccountJson(*target);
        logLine("switched active account to " + target->type + " '" + target->name + "'");
        mutate([&](json& s) {
            avatar_ = target->avatar;
            s["phase"] = "home";
            s["auth"]["status"] = "signedIn";
            s["auth"]["message"] = "";
            s["auth"]["error"] = nullptr;
            s["account"] = activeJson;
            s["accounts"] = vaultAccountsJson(vault);
            s["game"]["status"] = idle;
            s["game"]["data"] = dataFound;
            s["game"]["error"] = nullptr;
        });
        return ok();
    }
    if (method == "removeAccount") {
        const std::string targetId = stringParam(params, "id");
        if (targetId.empty()) return fail("bad_account", "No account id specified.");
        if (options_.mock) {
            mutate([&](json& s) {
                json next = json::array();
                for (const json& item : s["accounts"]) {
                    if (item.value("id", std::string()) != targetId) next.push_back(item);
                }
                s["accounts"] = next;
                if (next.empty()) {
                    s["account"] = nullptr;
                    s["phase"] = "signin";
                    s["auth"]["status"] = "signedOut";
                } else {
                    s["accounts"][0]["active"] = true;
                    json a = s["accounts"][0];
                    a.erase("active");
                    s["account"] = a;
                }
            });
            return ok();
        }
        AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
        std::string elyAccess, elyClient;
        if (const StoredAccount* victim = vault.find(targetId)) {
            if (victim->type == "elyby" && !victim->access.empty()) {
                elyAccess = victim->access;
                elyClient = victim->clientToken;
            }
        }
        if (!vault.remove(targetId)) return fail("not_found", "Account not found.");
        writeVault(accountsFile(), vault);
        if (!elyAccess.empty()) {
            enqueueMods([this, elyAccess, elyClient] { auth_.invalidateElyBy(elyAccess, elyClient); });
        }
        if (vault.accounts.empty()) {
            std::error_code ec;
            fs::remove(accountFile(), ec);
            json config = loadConfig();
            config.erase("accountCheck");
            saveConfig(config);
            mutate([&](json& s) {
                avatar_.clear();
                s["phase"] = "signin";
                s["account"] = nullptr;
                s["accounts"] = json::array();
                s["auth"]["status"] = "signedOut";
                s["auth"]["error"] = nullptr;
                s["auth"]["message"] = "";
            });
        } else {
            const StoredAccount* active = vault.active();
            const json activeJson = storedAccountJson(*active);
            mutate([&](json& s) {
                avatar_ = active->avatar;
                s["phase"] = "home";
                s["account"] = activeJson;
                s["accounts"] = vaultAccountsJson(vault);
                s["auth"]["status"] = "signedIn";
                s["auth"]["error"] = nullptr;
                s["auth"]["message"] = "";
            });
        }
        return ok();
    }
    if (method == "openAddAccount") {
        mutate([&](json& s) {
            s["phase"] = "signin";
            s["auth"]["status"] = "signedOut";
            s["auth"]["error"] = nullptr;
            s["auth"]["message"] = "";
        });
        return ok();
    }
    if (method == "cancelAddAccount") {
        cancel_ = true;
        if (hooks_.cancelSignIn) hooks_.cancelSignIn();
        mutate([&](json& s) {
            if (s["account"].is_object()) {
                s["phase"] = "home";
                s["auth"]["status"] = "signedIn";
                s["auth"]["error"] = nullptr;
                s["auth"]["message"] = "";
            }
        });
        return ok();
    }
    if (method == "cancelSignIn" || method == "cancelLaunch") {
        cancel_ = true;
        return ok();
    }
    if (method == "signOut") {
        cancel_ = true;
        if (hooks_.cancelSignIn) hooks_.cancelSignIn();
        if (!options_.mock) {
            AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
            if (!vault.activeId.empty()) {
                if (const StoredAccount* active = vault.active(); active && active->type == "elyby" && !active->access.empty()) {
                    const std::string t = active->access, c = active->clientToken;
                    enqueueMods([this, t, c] { auth_.invalidateElyBy(t, c); });
                }
                vault.remove(vault.activeId);
                writeVault(accountsFile(), vault);
            }
            if (vault.accounts.empty()) {
                std::error_code ec;
                fs::remove(accountFile(), ec);
                json config = loadConfig();
                config.erase("accountCheck");
                saveConfig(config);
                mutate([&](json& s) {
                    avatar_.clear();
                    s["phase"] = "signin";
                    s["account"] = nullptr;
                    s["accounts"] = json::array();
                    s["auth"]["status"] = "signedOut";
                    s["auth"]["error"] = nullptr;
                    s["auth"]["message"] = "";
                });
            } else {
                const StoredAccount* next = vault.active();
                const json nextJson = storedAccountJson(*next);
                mutate([&](json& s) {
                    avatar_ = next->avatar;
                    s["phase"] = "home";
                    s["account"] = nextJson;
                    s["accounts"] = vaultAccountsJson(vault);
                    s["auth"]["status"] = "signedIn";
                    s["auth"]["error"] = nullptr;
                    s["auth"]["message"] = "";
                });
            }
            return ok();
        }
        mutate([&](json& s) {
            avatar_.clear();
            s["phase"] = "signin";
            s["account"] = nullptr;
            s["accounts"] = json::array();
            s["auth"]["status"] = "signedOut";
            s["auth"]["error"] = nullptr;
            s["auth"]["message"] = "";
        });
        return ok();
    }
    if (method == "recheck") {
        if (!startJob("recheck", [this] { options_.mock ? mockJob("signIn") : silentSignInJob(); })) return fail("busy", "Something else is in progress.");
        return ok();
    }
    if (method == "launch") {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!state_["account"].is_object()) return fail("not_signed_in", "Sign in first.");
        }
        if (!startJob("launch", [this] { options_.mock ? mockJob("launch") : launchJob(); })) return fail("busy", "Something else is in progress.");
        return ok();
    }
    if (method == "retrySetup") {
        if (!startJob("setup", [this] { options_.mock ? mockJob("boot") : setupJob(); })) return fail("busy", "Something else is in progress.");
        return ok();
    }
    if (method == "openUrl") {
        const std::string url = stringParam(params, "url");
        if (!isSafeWebUrl(url)) return fail("bad_url", "Only https addresses can be opened.");
        openInBrowser(url);
        return ok();
    }
    if (method == "searchMods") {
        const std::string text = stringParam(params, "query");
        const std::string loader = stringParam(params, "loader");
        const int offset = params.is_object() && params.contains("offset") && params["offset"].is_number_integer() ? std::max(0, params["offset"].get<int>()) : 0;
        const int generation = ++modsSearchGeneration_;
        enqueueMods([this, id, generation, text, loader, offset] { searchModsTask(id, generation, text, loader, offset); });
        return {};  // (the answer comes through hooks_.emit when the network has answered)
    }
    if (method == "installMod") {
        const std::string projectId = stringParam(params, "projectId");
        if (!Modrinth::isProjectId(projectId)) return fail("bad_project", "That is not a Modrinth project.");
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_["mods"]["busy"].contains(projectId)) return fail("busy", "That mod is already being installed.");
        }
        const std::string title = stringParam(params, "title").substr(0, 200);
        const std::string loader = stringParam(params, "loader");
        mutate([&](json& s) { s["mods"]["busy"][projectId] = "Looking for the file…"; });
        enqueueMods([this, id, projectId, title, loader] { installModTask(id, projectId, title, loader); });
        return {};
    }
    if (method == "searchShaders") {
        const std::string text = stringParam(params, "query");
        enqueueMods([this, id, text] { searchShadersTask(id, text); });
        return {};  // (the answer comes through hooks_.emit when the network has answered)
    }
    if (method == "installShader") {
        const std::string projectId = stringParam(params, "projectId");
        if (!Modrinth::isProjectId(projectId)) return fail("bad_project", "That is not a Modrinth project.");
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_["shaders"]["busy"].contains(projectId)) return fail("busy", "That shader pack is already being installed.");
        }
        const std::string title = stringParam(params, "title").substr(0, 200);
        mutate([&](json& s) { s["shaders"]["busy"][projectId] = "Downloading…"; });
        enqueueMods([this, id, projectId, title] { installShaderTask(id, projectId, title); });
        return {};
    }
    if (method == "enableShader") {
        const std::string packId = stringParam(params, "id");
        if (packId.empty()) return fail("bad_shader", "No shader pack id.");
        // The id is the pack's file name, the name the client looks it up by.
        const falcon::ShaderPacks shaderPacks(shaderpacksDir());
        if (shaderPacks.find(packId) == nullptr) return fail("bad_shader", "No shader pack called " + packId + ".");
        mutate([&](json& s) { s["shaders"]["enabled"] = packId; });
        // The client reads its shader choice from falcon_options.txt (key "shaderPack", no space after the colon:
        // its parser keeps the text after ':' exactly). Written through the same reader/writer the game uses, so the
        // rest of the player's settings survive.
        falcon::OptionsFile options = falcon::OptionsFile::load(clientGameDir() / "falcon_options.txt");
        options.set("shaderPack", packId);
        if (!options.save(clientGameDir() / "falcon_options.txt")) logLine("could not save the shader choice to falcon_options.txt");
        answerLater(id, true, nlohmann::json{});
        return {};
    }
    if (method == "removeShader") {
        const std::string packId = stringParam(params, "id");
        if (packId.empty()) return fail("bad_shader", "No shader pack id.");
        bool wasEnabled = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            wasEnabled = state_["shaders"]["enabled"] == packId;
        }
        if (wasEnabled) {
            mutate([&](json& s) { s["shaders"]["enabled"] = ""; });
            falcon::OptionsFile options = falcon::OptionsFile::load(clientGameDir() / "falcon_options.txt");
            options.set("shaderPack", std::string());
            options.save(clientGameDir() / "falcon_options.txt");
        }
        enqueueMods([this, id, packId] { removeShaderTask(id, packId); });
        return {};
    }
    if (method == "setGameVersion") {
        const std::string ver = stringParam(params, "version");
        if (ver != "26.3" && ver != "26.4") {
            return fail("bad_version", "Supported versions are 26.3 and 26.4.");
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const std::string gStatus = state_["game"].value("status", "");
            if (gStatus == "working" || gStatus == "running") {
                return fail("busy", "Finish launching or close the game before switching versions.");
            }
            options_.gameVersion = ver;
        }
        if (!options_.mock && options_.mockState.empty()) {
            std::error_code ec;
            fs::create_directories(dataRoot(), ec);
            std::ofstream vf(dataRoot() / "game_version.txt", std::ios::trunc);
            if (vf) vf << ver << "\n";
        }
        const bool hasData = options_.mock || !options_.mockState.empty() || usableGameData().has_value();
        const std::string idle = gameIdleStatus();
        mutate([&](json& s) {
            s["app"]["gameVersion"] = ver;
            s["app"]["gameDir"] = narrow(files_.versionDir(ver).wstring());
            s["game"]["version"] = ver;
            s["game"]["status"] = idle;
            s["game"]["data"] = hasData;
            s["game"]["error"] = nullptr;
            s["mods"]["gameVersion"] = ver;
            s["shaders"]["gameVersion"] = ver;
        });
        logLine("switched active Minecraft version to " + ver);
        return ok();
    }
    if (method == "openFolder") {
        const std::string which = stringParam(params, "which");
        fs::path folder = dataRoot();
        if (which == "logs") folder /= "logs";
        else if (which == "mods") folder = modsDir();
        else if (which == "shaderpacks") folder = shaderpacksDir();
        else if (which == "game") folder = files_.versionDir(options_.gameVersion);
        std::error_code ec;
        fs::create_directories(folder, ec);
        openFolder(folder);
        return ok();
    }
    if (method == "setSetting") {
        const std::string key = stringParam(params, "key");
        // Fullscreen and VSync are the game's own options: the switches write its falcon_options.txt, which it reads when it starts.
        if ((key == "fullscreen" || key == "vsync") && params.contains("value") && params["value"].is_boolean()) {
            const bool value = params["value"].get<bool>();
            if (!options_.mock && options_.mockState.empty()) {
                falcon::OptionsFile gameOptions = falcon::OptionsFile::load(clientGameDir() / "falcon_options.txt");
                gameOptions.set(key == "vsync" ? "enableVsync" : "fullscreen", value);
                if (!gameOptions.save(clientGameDir() / "falcon_options.txt")) return fail("disk", "Could not save the game's settings.");
            }
            mutate([&](json& s) { s["settings"][key] = value; });
            return ok();
        }
        if ((key == "keepOpen" || key == "autoUpdate") && params.contains("value") && params["value"].is_boolean()) {
            const bool value = params["value"].get<bool>();
            json config = loadConfig();
            config[key] = value;
            if (!saveConfig(config)) return fail("disk", "Could not save launcher settings.");
            mutate([&](json& s) { s["settings"][key] = value; });
            return ok();
        }
        return fail("bad_setting", "Unknown setting.");
    }
    if (method == "quit" || method == "close") {
        if (hooks_.quit) hooks_.quit();
        return ok();
    }
    if (method == "maximize") {
        if (hooks_.maximize) hooks_.maximize();
        return ok();
    }
    if (method == "minimize") {
        if (hooks_.minimize) hooks_.minimize();
        return ok();
    }
    if (method == "getLog") {
        // The end of the client's log, for the page's Logs tab: the game's own log (the launcher's is not shown here). That is latest.log while the game runs, and when it does not,
        // the newest log of a run that ended (named by the time it started).
        std::string text;
        if (options_.mock || !options_.mockState.empty()) {
            text =
                "2026-11-14 18:02:19.150 INFO  [client] ---- Falcon 1.3.1 (Minecraft Java 26.4) ----\n"
                "2026-11-14 18:02:19.188 INFO  [gpu] vendor AMD; renderer Radeon RX 580; version 4.5.0 Core Profile Context\n"
                "2026-11-14 18:02:19.241 INFO  [options] render distance 8, simulation 6, LODs on (64 chunks, detail 2)\n"
                "2026-11-14 18:02:21.598 INFO  [world] playing world 'New World' (hills, seed 12345)\n"
                "2026-11-14 18:02:22.912 INFO  [world] spawn area loaded in 1.19 s\n"
                "2026-11-14 18:02:31.377 INFO  [render] 240 fps (4.2 ms); chunks 377, sections 310 of 1967 drawn\n";
        } else {
            const fs::path file = clientLogFile();
            if (file.empty() || !readFile(file, text)) {
                text = "The game has not been run yet: its log shows here, and is kept in the logs folder.";
            } else if (text.size() > 64 * 1024) {
                text.erase(0, text.size() - 64 * 1024);
                const std::size_t lineStart = text.find('\n');
                if (lineStart != std::string::npos) text.erase(0, lineStart + 1);  // (starts on a whole line)
            }
#ifdef __ANDROID__
            std::string exitInfo;
            if (readFile(dataRoot() / "logs" / "android_exit_info.log", exitInfo) && !exitInfo.empty()) {
                text += exitInfo;
            }
#endif
        }
        return ok(json{{"text", text}});
    }
    if (method == "startDrag") {
        if (hooks_.startDrag) hooks_.startDrag();
        return ok();
    }
    return fail("unknown_method", "Unknown method: " + method);
}

// What the game's options file says now (the game rewrites it as it runs).
void App::readGameOptions() {
    if (options_.mock || !options_.mockState.empty()) return;
    const falcon::OptionsFile gameOptions = falcon::OptionsFile::load(clientGameDir() / "falcon_options.txt");
    const bool fullscreen = gameOptions.getBool("fullscreen", false), vsync = gameOptions.getBool("enableVsync", true);
    mutate([&](json& s) {
        s["settings"]["fullscreen"] = fullscreen;
        s["settings"]["vsync"] = vsync;
    });
}

void App::uiReady() {
    readGameOptions();
    logLine("the UI is ready after " + std::to_string(static_cast<int>(millisSinceStart())) + " ms");
    const json installed = loadInstalledMods();
    const json blocked = scanBlockedMods();
    if (!booted_.exchange(true)) {
        mutate([&](json& s) {
            s["settings"]["keepOpen"] = loadConfig().value("keepOpen", true);
            s["settings"]["autoUpdate"] = autoUpdate();
            s["mods"]["installed"] = installed;
            s["mods"]["blocked"] = blocked;
        });
        beginBoot();
    } else {
        mutate([&](json& s) {  // (the page was reloaded: it gets the state again)
            s["mods"]["installed"] = installed;
            s["mods"]["blocked"] = blocked;
        });
    }
}

void App::beginBoot() {
    if (!options_.mockState.empty()) {
        applyMockState(options_.mockState);
        return;
    }
    if (options_.mock) {
        startJob("mock", [this] { mockJob("boot"); });
        return;
    }
    const json config = loadConfig();
    const bool setupDone = config.value("setupVersion", 0) >= kSetupVersion && bundledClientInstalled(dataRoot(), client_);
    if (setupDone) {
        const AccountVault vault = readVault(accountsFile(), accountFile(), config);
        if (const StoredAccount* active = vault.active()) {
            const std::string idle = gameIdleStatus();
            const bool dataFound = usableGameData().has_value();
            if (active->type == "offline" && !active->name.empty()) {
                logLine("restored offline account '" + active->name + "' (" + std::to_string(vault.accounts.size()) + " saved)");
                avatar_ = active->avatar.empty() ? mockAvatar() : active->avatar;
                json activeJson = storedAccountJson(*active);
                activeJson["avatar"] = avatar_;
                mutate([&](json& s) {
                    s["phase"] = "home";
                    s["auth"]["status"] = "signedIn";
                    s["auth"]["message"] = "";
                    s["auth"]["error"] = nullptr;
                    s["account"] = activeJson;
                    s["accounts"] = vaultAccountsJson(vault);
                    s["game"]["status"] = idle;
                    s["game"]["data"] = dataFound;
                    s["game"]["error"] = nullptr;
                });
                return;
            }
            if (active->type == "elyby" && !active->access.empty() && !active->name.empty()) {
                logLine("restored Ely.by account '" + active->name + "' (" + std::to_string(vault.accounts.size()) + " saved)");
                avatar_ = active->avatar.empty() ? mockAvatar() : active->avatar;
                json activeJson = storedAccountJson(*active);
                activeJson["avatar"] = avatar_;
                mutate([&](json& s) {
                    s["phase"] = "home";
                    s["auth"]["status"] = "signedIn";
                    s["auth"]["message"] = "";
                    s["auth"]["error"] = nullptr;
                    s["account"] = activeJson;
                    s["accounts"] = vaultAccountsJson(vault);
                    s["game"]["status"] = idle;
                    s["game"]["data"] = dataFound;
                    s["game"]["error"] = nullptr;
                });
                return;
            }
            if (active->type == "microsoft" && !active->refresh.empty() && !active->name.empty() && active->owns && active->hasProfile &&
                nowSeconds() - active->checkedAt <= kAccountCheckSeconds) {
                logLine("the Microsoft account was checked less than a day ago: going straight to the home screen");
                avatar_ = active->avatar;
                mutate([&](json& s) {
                    s["phase"] = "home";
                    s["auth"]["status"] = "signedIn";
                    s["auth"]["message"] = "";
                    s["auth"]["error"] = nullptr;
                    s["account"] = storedAccountJson(*active);
                    s["accounts"] = vaultAccountsJson(vault);
                    s["game"]["status"] = idle;
                    s["game"]["data"] = dataFound;
                    s["game"]["error"] = nullptr;
                });
                return;
            }
        }
        startJob("signin", [this] { silentSignInJob(); });
    } else {
        startJob("setup", [this] { setupJob(); });
    }
}

// ---------------------------------------------------------------------------------------------------------------------------
// Jobs
// ---------------------------------------------------------------------------------------------------------------------------

void App::setupJob() {
    mutate([&](json& s) {
        s["phase"] = "setup";
        s["setup"]["error"] = nullptr;
        s["setup"]["steps"] = json::array({stepJson("runtime", kRuntimeStep), stepJson("folders", "Creating the launcher's folders"),
                                           stepJson("client", "Installing the Falcon client"), stepJson("shortcut", kShortcutStep),
                                           stepJson("finish", "Finishing up")});
    });
    const auto pause = [&] { std::this_thread::sleep_for(std::chrono::milliseconds(140)); };  // (so each step can be read)
    const auto failStep = [&](const char* id, const Error& e) {
        logLine(std::string("setup step '") + id + "' failed: " + e.message);
        setStep(id, "error", e.message);
        mutate([&](json& s) { s["setup"]["error"] = errorJson(e); });
    };

    setStep("runtime", "active");
    pause();
    // (Without WebView2, as on Windows 7, Microsoft's sign-in page opens in the player's own browser: nothing is missing.)
    setStep("runtime", "done", webView2RuntimeInstalled() ? kRuntimeDone : "No WebView2: you sign in with your browser");

    setStep("folders", "active");
    pause();
    std::error_code ec;
    for (const char* sub : {"client", "game", "logs", "webview"}) fs::create_directories(dataRoot() / sub, ec);
    if (ec) return failStep("folders", {"disk", "Cannot create " + narrow(dataRoot().wstring()) + ": " + ec.message()});
    setStep("folders", "done", narrow(dataRoot().wstring()));

    setStep("client", "active");
    const auto exe = installBundledClient(dataRoot(), client_);
    if (!exe) return failStep("client", exe.error);
    pause();
    setStep("client", "done");

    setStep("shortcut", "active");
    pause();
    // (A launcher started with its own data folder, as the tests and development do, leaves the Start menu alone.)
    setStep("shortcut", std::getenv("FALCON_LAUNCHER_HOME") == nullptr && createStartMenuShortcut() ? "done" : "skipped");

    setStep("finish", "active");
    json config = loadConfig();
    config["setupVersion"] = kSetupVersion;
    saveConfig(config);
    pause();
    setStep("finish", "done");

    silentSignInJob();  // and straight on to the account
}

void App::silentSignInJob() {
    const AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
    mutate([&](json& s) {
        s["phase"] = "signin";
        s["auth"]["error"] = nullptr;
        s["accounts"] = vaultAccountsJson(vault);
    });
    const StoredAccount* active = vault.active();
    if (active == nullptr) {
        mutate([&](json& s) {
            s["auth"]["status"] = "signedOut";
            s["auth"]["message"] = "";
        });
        return;
    }
    const std::string idle = gameIdleStatus();
    const bool dataFound = usableGameData().has_value();
    if (active->type == "offline" && !active->name.empty()) {
        avatar_ = active->avatar.empty() ? mockAvatar() : active->avatar;
        json activeJson = storedAccountJson(*active);
        activeJson["avatar"] = avatar_;
        mutate([&](json& s) {
            s["phase"] = "home";
            s["auth"]["status"] = "signedIn";
            s["auth"]["message"] = "";
            s["auth"]["error"] = nullptr;
            s["account"] = activeJson;
            s["accounts"] = vaultAccountsJson(vault);
            s["game"]["status"] = idle;
            s["game"]["data"] = dataFound;
            s["game"]["error"] = nullptr;
        });
        return;
    }
    if (active->type == "elyby" && !active->access.empty()) {
        mutate([&](json& s) {
            s["auth"]["status"] = "working";
            s["auth"]["message"] = "Checking your Ely.by session…";
        });
        AccountVault updated = vault;
        StoredAccount* slot = updated.active();
        if (!auth_.validateElyBy(slot->access, slot->clientToken)) {
            const auto refreshed = auth_.refreshElyBy(slot->access, slot->clientToken);
            if (!refreshed) {
                if (refreshed.error.code == "invalid_grant") {
                    mutate([&](json& s) {
                        s["auth"]["status"] = "signedOut";
                        s["auth"]["message"] = "Your Ely.by session expired. Sign in again to refresh it.";
                    });
                    return;
                }
                return setAuthError(refreshed.error);
            }
            slot->access = refreshed->accessToken;
            if (!refreshed->clientToken.empty()) slot->clientToken = refreshed->clientToken;
            if (!refreshed->name.empty()) slot->name = refreshed->name;
            if (!refreshed->uuid.empty()) slot->uuid = refreshed->uuid;
        }
        const CachedElyBySkin elySkin = syncElyBySkin(slot->name, slot->uuid);
        if (!elySkin.avatar.empty()) slot->avatar = elySkin.avatar;
        slot->checkedAt = nowSeconds();
        writeVault(accountsFile(), updated);
        avatar_ = slot->avatar.empty() ? mockAvatar() : slot->avatar;
        json activeJson = storedAccountJson(*slot);
        activeJson["avatar"] = avatar_;
        mutate([&](json& s) {
            s["phase"] = "home";
            s["auth"]["status"] = "signedIn";
            s["auth"]["message"] = "";
            s["auth"]["error"] = nullptr;
            s["account"] = activeJson;
            s["accounts"] = vaultAccountsJson(updated);
            s["game"]["status"] = idle;
            s["game"]["data"] = dataFound;
            s["game"]["error"] = nullptr;
        });
        return;
    }
    if (active->refresh.empty()) {
        mutate([&](json& s) {
            s["auth"]["status"] = "signedOut";
            s["auth"]["message"] = "";
        });
        return;
    }
    if (!auth_.configured()) return setAuthError({"not_configured", "This launcher has no Microsoft application id, so it cannot check your account."});
    mutate([&](json& s) {
        s["auth"]["status"] = "working";
        s["auth"]["message"] = "Signing you in…";
    });
    const auto tokens = auth_.refresh(active->refresh);
    if (tokens) return finishSignIn(*tokens);
    if (tokens.error.code == "invalid_grant") {
        AccountVault updated = vault;
        updated.remove(active->id);
        writeVault(accountsFile(), updated);
        if (updated.accounts.empty()) {
            std::error_code ec;
            fs::remove(accountFile(), ec);
        }
        mutate([&](json& s) {
            s["accounts"] = vaultAccountsJson(updated);
            s["auth"]["status"] = "signedOut";
            s["auth"]["message"] = "Your Microsoft sign-in has expired. Please sign in again.";
        });
        return;
    }
    setAuthError(tokens.error);
}

void App::signInElyByJob(const json& id, std::string username, std::string password, std::string totp) {
    if (options_.mock) {
        const std::string uuid = offlineUuidFor("ElyBy:" + username);
        const std::string accId = accountIdOf("elyby", uuid, username);
        const std::string av = mockAvatar();
        const json activeJson = {{"id", accId}, {"type", "elyby"}, {"name", username}, {"uuid", uuid},
                                 {"owns", true}, {"hasProfile", true}, {"offline", false}, {"avatar", av}};
        mutate([&](json& s) {
            avatar_ = av;
            s["phase"] = "home";
            s["auth"]["status"] = "signedIn";
            s["auth"]["message"] = "";
            s["auth"]["error"] = nullptr;
            s["account"] = activeJson;
            syncAccountsState(s, accId, activeJson);
            s["game"]["status"] = "ready";
            s["game"]["data"] = true;
            s["game"]["error"] = nullptr;
        });
        answerLater(id, true, activeJson);
        return;
    }
    mutate([&](json& s) {
        s["auth"]["status"] = "working";
        s["auth"]["message"] = "Signing in to Ely.by…";
        s["auth"]["error"] = nullptr;
    });
    const std::string clientToken = randomHex(16);
    const auto res = auth_.authenticateElyBy(username, password, totp, clientToken);
    if (!res) {
        mutate([&](json& s) {
            s["auth"]["status"] = "signedOut";
            s["auth"]["message"] = "";
        });
        answerLater(id, false, errorJson(res.error));
        return;
    }
    const CachedElyBySkin elySkin = syncElyBySkin(res->name, res->uuid);
    const std::string fetchedAvatar = !elySkin.avatar.empty() ? elySkin.avatar : (!res->skinUrl.empty() ? fetchAvatar(res->skinUrl) : std::string());
    const std::string av = fetchedAvatar.empty() ? mockAvatar() : fetchedAvatar;
    StoredAccount a;
    a.type = "elyby";
    a.name = res->name;
    a.uuid = res->uuid;
    a.id = accountIdOf("elyby", a.uuid, a.name);
    a.avatar = av;
    a.owns = true;
    a.hasProfile = true;
    a.access = res->accessToken;
    a.clientToken = res->clientToken;
    a.accessAt = nowSeconds();
    a.checkedAt = nowSeconds();

    AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
    vault.upsertAndActivate(a);
    writeVault(accountsFile(), vault);

    const std::string idle = gameIdleStatus();
    const bool dataFound = usableGameData().has_value();
    const json activeJson = storedAccountJson(a);
    logLine("signed in to Ely.by as '" + a.name + "' (" + a.uuid + ")");
    mutate([&](json& s) {
        avatar_ = av;
        s["phase"] = "home";
        s["auth"]["status"] = "signedIn";
        s["auth"]["message"] = "";
        s["auth"]["error"] = nullptr;
        s["account"] = activeJson;
        s["accounts"] = vaultAccountsJson(vault);
        s["game"]["status"] = idle;
        s["game"]["data"] = dataFound;
        s["game"]["error"] = nullptr;
    });
    answerLater(id, true, activeJson);
}

void App::signInJob() {
    if (!auth_.configured()) return setAuthError({"not_configured", "This launcher has no Microsoft application id, so it cannot sign anyone in. See launcher/README.md."});
    mutate([&](json& s) {
        s["auth"]["error"] = nullptr;
        s["auth"]["message"] = "";
    });
    // Only reuse an existing legacy refresh token when no multi-account vault exists yet;
    // when adding another account, always open the Microsoft sign-in window so they can choose any account.
    std::error_code vaultEc;
    if (!fs::exists(accountsFile(), vaultEc)) {
        if (const SavedSignIn saved = readSignIn(accountFile()); !saved.refresh.empty()) {
            mutate([&](json& s) {
                s["auth"]["status"] = "working";
                s["auth"]["message"] = "Signing you in…";
            });
            const auto tokens = auth_.refresh(saved.refresh);
            if (tokens) return finishSignIn(*tokens);
            if (tokens.error.code != "invalid_grant") return setAuthError(tokens.error);
            std::error_code ec;
            fs::remove(accountFile(), ec);
        }
    }
    bool inBrowser = false;
#ifdef _WIN32
    // Without the web view (Windows 7, some cut-down Windows 10) the page opens in the player's own browser. (The variable is for trying it.)
    inBrowser = std::getenv("FALCON_BROWSER_SIGNIN") != nullptr || !webView2RuntimeInstalled();
#endif
    if (!inBrowser && !hooks_.beginSignIn) return setAuthError({"window", "There is no window to sign in with."});

    // Microsoft's own page, in a window of the launcher. It ends at the redirect address with a code, which the window hands back here.
    struct Wait {
        std::mutex mutex;
        std::condition_variable changed;
        bool done = false;
        std::string url, error;
    };
    const auto wait = std::make_shared<Wait>();
    const std::string state = randomHex(16);
    mutate([&](json& s) {
        s["auth"]["status"] = "waiting";
        s["auth"]["message"] = "Finish signing in in the Microsoft window.";
        s["auth"]["browser"] = inBrowser;
        s["auth"]["url"] = inBrowser ? auth_.authorizeUrl(state) : std::string();
    });
#ifdef _WIN32
    if (inBrowser) {
        // This client id only redirects to Microsoft's own blank page, never back to the launcher, so the player copies that page's address:
        // the clipboard is watched while waiting, and only an address of that page carrying this attempt's state is taken.
        openInBrowser(auth_.authorizeUrl(state));
        while (!cancel_.load() && !stopping_.load()) {
            const std::string copied = clipboardText();
            const AuthRedirect seen = AuthService::parseRedirect(copied);
            if (seen.state == state && (!seen.code.empty() || !seen.error.empty())) {
                wait->url = copied;
                wait->done = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
        }
        if (!wait->done) {
            return mutate([&](json& s) {
                s["auth"]["status"] = "signedOut";
                s["auth"]["message"] = "";
            });
        }
    } else
#endif
    hooks_.beginSignIn(auth_.authorizeUrl(state), kRedirectUri, [wait](const std::string& url, const std::string& error) {
        std::lock_guard<std::mutex> lock(wait->mutex);
        wait->url = url;
        wait->error = error;
        wait->done = true;
        wait->changed.notify_all();
    });
    {
        std::unique_lock<std::mutex> lock(wait->mutex);
        while (!wait->done && !cancel_.load() && !stopping_.load()) wait->changed.wait_for(lock, std::chrono::milliseconds(100));
        if (!wait->done) {  // cancelled in the UI, or the launcher is closing: the window goes away
            lock.unlock();
            if (hooks_.cancelSignIn) hooks_.cancelSignIn();
            return mutate([&](json& s) {
                s["auth"]["status"] = "signedOut";
                s["auth"]["message"] = "";
            });
        }
    }
    if (wait->error == "cancelled") {
        return mutate([&](json& s) {
            s["auth"]["status"] = "signedOut";
            s["auth"]["message"] = "";
        });
    }
    if (!wait->error.empty()) return setAuthError({"window", "The sign-in window could not be shown: " + wait->error});

    const AuthRedirect redirect = AuthService::parseRedirect(wait->url);
    if (!redirect.error.empty()) {
        if (redirect.error == "access_denied") return setAuthError({"declined", "The sign-in was declined."});
        return setAuthError({"service", "Microsoft stopped the sign-in (" + redirect.error + ")" + (redirect.errorDescription.empty() ? "" : ": " + redirect.errorDescription.substr(0, 200))});
    }
    if (redirect.code.empty() || redirect.state != state) return setAuthError({"bad_response", "Microsoft's answer to the sign-in was not understood. Please try again."});

    mutate([&](json& s) {
        s["auth"]["status"] = "working";
        s["auth"]["message"] = "Signing you in…";
    });
    const auto tokens = auth_.exchangeCode(redirect.code);
    if (!tokens) return setAuthError(tokens.error);
    if (!tokens->refreshToken.empty()) protectToFile(accountFile(), tokens->refreshToken);
    else logLine("Microsoft sent no refresh token: the player will have to sign in again next time");
    finishSignIn(*tokens);
}

std::string App::fetchAvatar(const std::string& skinUrl) {
    if (!isSkinUrl(skinUrl)) return {};
    std::string url = skinUrl;
    if (url.rfind("http://", 0) == 0) url.insert(4, "s");  // (the profile lists the address with http; the server speaks https)
    const HttpResponse r = http_.get(url, {{"Accept", "image/png"}});
    if (!r.ok() || r.body.empty() || r.body.size() > 1024 * 1024) return {};
    return avatarFromSkin(r.body);
}

App::CachedElyBySkin App::syncElyBySkin(const std::string& username, const std::string& uuid) {
    CachedElyBySkin out;
    std::string key;
    for (const char c : uuid) {
        if (std::isalnum(static_cast<unsigned char>(c))) key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (key.empty()) key = offlineUuidFor("ElyBy:" + username);
    std::error_code ec;
    const fs::path dir = dataRoot() / "elyby_skins";
    fs::create_directories(dir, ec);
    const fs::path skinFile = dir / (key + ".png");
    const fs::path metaFile = dir / (key + ".meta");
    const fs::path capeFile = dir / (key + "_cape.png");

    const auto isPng = [](const std::string& bytes) {
        return bytes.size() > 8 && bytes.size() <= 2u * 1024u * 1024u &&
               bytes.compare(0, 8, "\x89PNG\r\n\x1a\n", 8) == 0;
    };
    const auto downloadPng = [&](const std::string& rawUrl) -> std::string {
        if (!isSkinUrl(rawUrl)) return {};
        std::string url = rawUrl;
        if (url.rfind("http://", 0) == 0) url.insert(4, "s");
        const HttpResponse r = http_.get(url, {{"Accept", "image/png"}});
        if (r.ok() && isPng(r.body)) return r.body;
        // Fallback to original http:// only if https:// failed without an HTTP error.
        if (r.status == 0 && rawUrl.rfind("http://", 0) == 0) {
            const HttpResponse r2 = http_.get(rawUrl, {{"Accept", "image/png"}});
            if (r2.ok() && isPng(r2.body)) return r2.body;
        }
        return {};
    };
    const auto writeBytes = [](const fs::path& p, const std::string& bytes) {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (f) f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };

    const ElyByTextures tex = auth_.fetchElyByTextures(username);
    if (!tex.skinUrl.empty()) {
        const std::string png = downloadPng(tex.skinUrl);
        if (!png.empty()) {
            writeBytes(skinFile, png);
            writeBytes(metaFile, tex.slim ? "slim" : "classic");
            out.skinPath = skinFile;
            out.slim = tex.slim;
            out.avatar = avatarFromSkin(png);
            logLine("fetched Ely.by skin for '" + username + "'" + (tex.slim ? " (slim)" : " (classic)"));
        }
    } else if (tex.fetched) {
        fs::remove(skinFile, ec);
        fs::remove(metaFile, ec);
    }
    if (out.skinPath.empty() && !tex.fetched && fs::exists(skinFile, ec)) {
        out.skinPath = skinFile;
        std::ifstream mf(metaFile);
        std::string m;
        if (mf && (mf >> m)) out.slim = (m == "slim");
        std::ifstream sf(skinFile, std::ios::binary);
        if (sf) {
            const std::string bytes((std::istreambuf_iterator<char>(sf)), std::istreambuf_iterator<char>());
            out.avatar = avatarFromSkin(bytes);
        }
        logLine("using cached Ely.by skin for '" + username + "'");
    }

    if (!tex.capeUrl.empty()) {
        const std::string png = downloadPng(tex.capeUrl);
        if (!png.empty()) {
            writeBytes(capeFile, png);
            out.capePath = capeFile;
        }
    } else if (tex.fetched) {
        fs::remove(capeFile, ec);
    }
    if (out.capePath.empty() && !tex.fetched && fs::exists(capeFile, ec)) {
        out.capePath = capeFile;
    }
    return out;
}

void App::finishSignIn(const MicrosoftTokens& tokens) {
    mutate([&](json& s) {
        s["auth"]["status"] = "working";
        s["auth"]["message"] = "Checking your Minecraft account…";
    });
    const auto account = auth_.minecraftAccount(tokens.accessToken);
    if (!account) return setAuthError(account.error);
    {   // both tokens are kept: the refresh token renews the sign-in, the Minecraft one starts the game without asking again while it lasts
        SavedSignIn signIn;
        signIn.refresh = tokens.refreshToken;
        signIn.access = account->accessToken;
        signIn.accessAt = nowSeconds();
        signIn.accessLife = account->expiresInSeconds;
        writeSignIn(accountFile(), signIn);
    }
    logLine(std::string("signed in; owns Java Edition: ") + (account->ownsGame ? "yes" : "no") + "; profile: " + (account->hasProfile ? "yes" : "no"));
    const std::string avatar = account->hasProfile ? fetchAvatar(account->skinUrl) : std::string();
    {   // what was just checked is good for kAccountCheckSeconds: the next starts skip the entitlements and the profile
        json config = loadConfig();
        config["accountCheck"] = json{{"at", nowSeconds()}, {"owns", account->ownsGame}, {"hasProfile", account->hasProfile}, {"name", account->name}, {"uuid", account->uuid}, {"avatar", avatar}};
        saveConfig(config);
    }
    AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
    StoredAccount stored;
    stored.type = "microsoft";
    stored.name = account->name;
    stored.uuid = account->uuid;
    stored.id = accountIdOf("microsoft", stored.uuid, stored.name);
    stored.avatar = avatar;
    stored.owns = account->ownsGame;
    stored.hasProfile = account->hasProfile;
    stored.refresh = tokens.refreshToken;
    stored.access = account->accessToken;
    stored.accessAt = nowSeconds();
    stored.accessLife = account->expiresInSeconds;
    stored.checkedAt = nowSeconds();
    vault.upsertAndActivate(stored);
    writeVault(accountsFile(), vault);

    const bool dataFound = usableGameData().has_value();
    const std::string idle = gameIdleStatus();
    mutate([&](json& s) {
        avatar_ = avatar;
        s["phase"] = "home";
        s["auth"]["status"] = "signedIn";
        s["auth"]["message"] = "";
        s["auth"]["error"] = nullptr;
        s["account"] = accountJson(*account, avatar_, false, "microsoft");
        s["accounts"] = vaultAccountsJson(vault);
        s["game"]["status"] = idle;
        s["game"]["data"] = dataFound;
        s["game"]["error"] = nullptr;
    });
}

void App::launchJob() {
    // 1. the bundled client is in place
    setGameProgress("working", {"client", "Preparing the Silk client", 0, 0});
    const auto exe = installBundledClient(dataRoot(), client_);
    if (!exe) return setGameError(exe.error);

    // 2. the active account is checked (Offline, Ely.by, or Microsoft)
    setGameProgress("working", {"account", "Checking your account", 0, 0});
    AccountVault vault = readVault(accountsFile(), accountFile(), loadConfig());
    StoredAccount* active = vault.active();
    MinecraftAccount account;
    std::string sessionServer;
    CachedElyBySkin elySkin;
    if (active == nullptr) {
        mutate([&](json& s) {
            s["phase"] = "signin";
            s["account"] = nullptr;
            s["accounts"] = json::array();
            s["auth"]["status"] = "signedOut";
        });
        return;
    }
    if (active->type == "offline" && !active->name.empty()) {
        account.name = active->name;
        account.uuid = active->uuid.empty() ? offlineUuidFor(active->name) : active->uuid;
        account.ownsGame = true;
        account.hasProfile = true;
        account.accessToken.clear();
        logLine("starting the game with offline account '" + account.name + "'");
        mutate([&](json& s) { s["account"] = storedAccountJson(*active); });
    } else if (active->type == "elyby") {
        if (active->access.empty()) {
            mutate([&](json& s) {
                s["phase"] = "signin";
                s["auth"]["status"] = "signedOut";
                s["auth"]["message"] = "Sign in to your Ely.by account again.";
            });
            return;
        }
        if (!auth_.validateElyBy(active->access, active->clientToken)) {
            const auto refreshed = auth_.refreshElyBy(active->access, active->clientToken);
            if (!refreshed) {
                if (refreshed.error.code == "invalid_grant") {
                    mutate([&](json& s) {
                        s["phase"] = "signin";
                        s["auth"]["status"] = "signedOut";
                        s["auth"]["message"] = "Your Ely.by session expired. Please sign in again.";
                    });
                    return;
                }
                return setGameError(refreshed.error);
            }
            active->access = refreshed->accessToken;
            if (!refreshed->clientToken.empty()) active->clientToken = refreshed->clientToken;
            if (!refreshed->name.empty()) active->name = refreshed->name;
            if (!refreshed->uuid.empty()) active->uuid = refreshed->uuid;
            active->accessAt = nowSeconds();
            active->checkedAt = nowSeconds();
            writeVault(accountsFile(), vault);
        }
        account.name = active->name;
        account.uuid = active->uuid;
        account.ownsGame = true;
        account.hasProfile = true;
        account.accessToken = active->access;
        sessionServer = kElyBySessionServer;
        elySkin = syncElyBySkin(account.name, account.uuid);
        if (!elySkin.avatar.empty() && elySkin.avatar != active->avatar) {
            active->avatar = elySkin.avatar;
            writeVault(accountsFile(), vault);
        }
        logLine("starting the game with Ely.by account '" + account.name + "'");
        mutate([&](json& s) {
            s["account"] = storedAccountJson(*active);
            s["accounts"] = vaultAccountsJson(vault);
        });
    } else {
        if (active->refresh.empty()) {
            mutate([&](json& s) {
                s["phase"] = "signin";
                s["auth"]["status"] = "signedOut";
            });
            return;
        }
        const bool accessFresh = !active->access.empty() && active->accessLife > 0 && nowSeconds() < active->accessAt + active->accessLife - kAccessTokenMarginSeconds;
        const bool checkFresh = active->owns && active->hasProfile && !active->name.empty() && (nowSeconds() - active->checkedAt <= kAccountCheckSeconds);
        if (checkFresh && accessFresh) {
            account.name = active->name;
            account.uuid = active->uuid;
            account.ownsGame = true;
            account.hasProfile = true;
            account.accessToken = active->access;
            logLine("the Microsoft sign-in is still good: starting the game without asking Microsoft again");
        } else {
            auto tokens = auth_.refresh(active->refresh);
            if (!tokens && tokens.error.code == "invalid_grant") tokens = auth_.refresh(active->refresh);
            if (!tokens) {
                if (tokens.error.code == "invalid_grant") {
                    vault.remove(active->id);
                    writeVault(accountsFile(), vault);
                    mutate([&](json& s) {
                        s["phase"] = "signin";
                        s["account"] = vault.active() ? storedAccountJson(*vault.active()) : json(nullptr);
                        s["accounts"] = vaultAccountsJson(vault);
                        s["auth"]["status"] = "signedOut";
                        s["auth"]["message"] = "Your Microsoft sign-in has expired. Please sign in again.";
                    });
                    return;
                }
                return setGameError(tokens.error);
            }
            const auto checked = auth_.minecraftAccount(tokens->accessToken);
            if (!checked) return setGameError(checked.error);
            account = *checked;
            if (!tokens->refreshToken.empty()) active->refresh = tokens->refreshToken;
            active->access = account.accessToken;
            active->accessAt = nowSeconds();
            active->accessLife = account.expiresInSeconds;
            active->checkedAt = nowSeconds();
            active->name = account.name;
            active->uuid = account.uuid;
            active->owns = account.ownsGame;
            active->hasProfile = account.hasProfile;
            writeVault(accountsFile(), vault);
            SavedSignIn legacy;
            legacy.refresh = active->refresh;
            legacy.access = active->access;
            legacy.accessAt = active->accessAt;
            legacy.accessLife = active->accessLife;
            writeSignIn(accountFile(), legacy);
        }
        mutate([&](json& s) {
            s["account"] = storedAccountJson(*active);
            s["accounts"] = vaultAccountsJson(vault);
        });
        if (!account.ownsGame || !account.hasProfile) {
            mutate([&](json& s) { s["game"]["status"] = gameIdleStatus(); });
            return;
        }
    }

    // 3. the game's files, from Mojang
    if (!files_.isInstalled(options_.gameVersion)) {
        const auto installed = files_.install(options_.gameVersion, [&](const InstallProgress& p) { setGameProgress("working", p); }, cancel_);
        if (!installed) {
            if (installed.error.code == "cancelled") {
                mutate([&](json& s) {
                    s["game"]["status"] = "missing";
                    s["game"]["error"] = nullptr;
                });
                return;
            }
            return setGameError(installed.error);
        }
    }
    // The client's own version may have no tables yet (26.4 has none), and then it reads an older version's data folder. A PC that has
    // never run Falcon has no such folder, so it is fetched here: that version's game data and the tables, without its sounds.
    if (const std::string older = files_.tablesVersion(); !usableGameData() && !older.empty()) {
        const auto fetched = files_.install(older, [&](const InstallProgress& p) { setGameProgress("working", p); }, cancel_, true);
        if (!fetched) {
            if (fetched.error.code == "cancelled") {
                mutate([&](json& s) {
                    s["game"]["status"] = gameIdleStatus();
                    s["game"]["error"] = nullptr;
                });
                return;
            }
            return setGameError(fetched.error);
        }
    }
    if (cancel_.load()) return mutate([&](json& s) { s["game"]["status"] = gameIdleStatus(); });

    // 4. start it
    setGameProgress("working", {"start", "Starting Falcon", 0, 0});
    // (Falcon's data tables were downloaded into the game folder with the game's files, which is where the client looks. While
    // this version's tables have not been exported, an older version's complete data folder stands in beside its assets.)
    const std::optional<fs::path> exportedData = usableGameData();
    const int proto = falcon::gameVersionInfoFor(options_.gameVersion).protocolVersion;
#ifdef _WIN32
    std::wstring command = quoteArg(exe->wstring()) + L" --assets " + quoteArg(files_.assetsDir(options_.gameVersion).wstring()) + L" --username " + quoteArg(widen(account.name)) + L" --uuid " +
                           quoteArg(widen(account.uuid)) + L" --game-version " + quoteArg(widen(options_.gameVersion)) + L" --protocol " + std::to_wstring(proto);
    if (!sessionServer.empty()) command += L" --session-server " + quoteArg(widen(sessionServer));
    if (!elySkin.skinPath.empty()) {
        command += L" --skin " + quoteArg(elySkin.skinPath.wstring());
        if (elySkin.slim) command += L" --skin-slim";
    }
    if (!elySkin.capePath.empty()) command += L" --cape " + quoteArg(elySkin.capePath.wstring());
    if (exportedData && *exportedData != files_.versionDir(options_.gameVersion)) command += L" --data " + quoteArg(exportedData->wstring());
    command += L" --size 1280x720";  // (an ordinary window with its system title bar, of a good size)
    logLine("starting the client; game data: " + (exportedData ? narrow(exportedData->wstring()) : std::string("none found")));
    mutate([&](json& s) { s["game"]["data"] = exportedData.has_value(); });
    // The client is checked once more immediately before it runs: a valid Authenticode signature, and when the launcher was built naming a publisher
    // (FALCON_LAUNCHER_PUBLISHER) the signer must be that publisher. A development build has no certificate; that is reported and allowed. A signature
    // that is present but does not verify, or one from somebody else, stops the launch: the file on disk is then not the client this launcher carries.
    const FileSignature clientSignature = verifyFileSignature(*exe, FALCON_LAUNCHER_PUBLISHER);
    if (clientSignature.state == FileSignature::State::Invalid) {
        return setGameError({"untrusted", "The Falcon client could not be verified (" + clientSignature.error + "). Nothing was started."});
    }
    logLine(clientSignature.state == FileSignature::State::Signed ? "client signed by " + clientSignature.publisher : std::string("client is unsigned (a development build)"));
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring mutableCommand = command;
    // The client asks Mojang itself whether this account owns the game, with the account's Minecraft access token: it gets the token in its environment, for this
    // one start only (the variable is gone from the launcher again at once).
    SetEnvironmentVariableW(L"FALCON_MC_TOKEN", widen(account.accessToken).c_str());
    // A client file Windows cannot start (damaged or not a program) must make CreateProcess fail, not raise a hidden hard-error dialog that hangs the launch.
    const UINT previousErrorMode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    const BOOL started = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, FALSE, 0, nullptr, exe->parent_path().c_str(), &si, &pi);
    const DWORD startError = GetLastError();
    SetErrorMode(previousErrorMode);
    SetEnvironmentVariableW(L"FALCON_MC_TOKEN", nullptr);
    if (!started) {
        return setGameError({"spawn", "The game could not be started (error " + std::to_string(startError) + ")."});
    }
    CloseHandle(pi.hThread);
    logLine("started the client, process " + std::to_string(pi.dwProcessId));
    mutate([&](json& s) {
        s["game"]["status"] = "running";
        s["game"]["label"] = "Falcon is running";
        s["game"]["error"] = nullptr;
    });
    if (hooks_.gameRunning) hooks_.gameRunning(true);
    while (WaitForSingleObject(pi.hProcess, 500) == WAIT_TIMEOUT) {
        if (stopping_.load()) break;  // (the launcher is closing: the game is left running)
    }
    CloseHandle(pi.hProcess);
#else
    std::vector<std::string> arguments = {exe->string(), "--assets", files_.assetsDir(options_.gameVersion).string(), "--username", account.name, "--uuid", account.uuid,
                                          "--game-version", options_.gameVersion, "--protocol", std::to_string(proto)};
    if (!sessionServer.empty()) {
        arguments.push_back("--session-server");
        arguments.push_back(sessionServer);
    }
    if (!elySkin.skinPath.empty()) {
        arguments.push_back("--skin");
        arguments.push_back(elySkin.skinPath.string());
        if (elySkin.slim) arguments.push_back("--skin-slim");
    }
    if (!elySkin.capePath.empty()) {
        arguments.push_back("--cape");
        arguments.push_back(elySkin.capePath.string());
    }
    if (exportedData && *exportedData != files_.versionDir(options_.gameVersion)) {
        arguments.push_back("--data");
        arguments.push_back(exportedData->string());
    }
    arguments.push_back("--size");
    arguments.push_back("1280x720");  // (an ordinary window with its system title bar, of a good size)
    logLine("starting the client; game data: " + (exportedData ? exportedData->string() : std::string("none found")));
    mutate([&](json& s) { s["game"]["data"] = exportedData.has_value(); });
    if (hooks_.launchClient) {
        {
            std::lock_guard<std::mutex> lock(clientExitMutex_);
            clientRunning_ = true;
        }
        std::string launchError;
        if (!hooks_.launchClient(arguments, account.accessToken, launchError)) {
            {
                std::lock_guard<std::mutex> lock(clientExitMutex_);
                clientRunning_ = false;
            }
            return setGameError({"spawn", launchError.empty() ? "The game could not be started." : launchError});
        }
        logLine("started the client via host launch hook");
        mutate([&](json& s) {
            s["game"]["status"] = "running";
            s["game"]["label"] = "Falcon is running";
            s["game"]["error"] = nullptr;
        });
        if (hooks_.gameRunning) hooks_.gameRunning(true);
        std::unique_lock<std::mutex> lock(clientExitMutex_);
        clientExitCv_.wait(lock, [this] { return !clientRunning_ || stopping_.load(); });
    } else {
#ifdef __ANDROID__
        return setGameError({"spawn", "No Android launch hook registered."});
#else
        // The client asks Mojang itself whether this account owns the game, with the account's Minecraft access token: the child gets it in its own environment for this one start
        // (the launcher's own environment is never changed, and the child wipes it from its memory as soon as it has read it).
        std::vector<std::string> environment;
        for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
            if (std::strncmp(*entry, "FALCON_MC_TOKEN=", 16) != 0) environment.emplace_back(*entry);
        }
        environment.push_back("FALCON_MC_TOKEN=" + account.accessToken);
        std::vector<char*> argv, envp;
        for (std::string& a : arguments) argv.push_back(a.data());
        argv.push_back(nullptr);
        for (std::string& e : environment) envp.push_back(e.data());
        envp.push_back(nullptr);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        const std::string workingDirectory = exe->parent_path().string();
        posix_spawn_file_actions_addchdir_np(&actions, workingDirectory.c_str());
        pid_t child = 0;
        const int startError = posix_spawn(&child, exe->c_str(), &actions, nullptr, argv.data(), envp.data());
        posix_spawn_file_actions_destroy(&actions);
        std::fill(environment.back().begin(), environment.back().end(), '\0');  // (the copy of the token in this process)
        if (startError != 0) {
            return setGameError({"spawn", "The game could not be started (error " + std::to_string(startError) + ": " + std::strerror(startError) + ")."});
        }
        logLine("started the client, process " + std::to_string(child));
        mutate([&](json& s) {
            s["game"]["status"] = "running";
            s["game"]["label"] = "Falcon is running";
            s["game"]["error"] = nullptr;
        });
        if (hooks_.gameRunning) hooks_.gameRunning(true);
        for (;;) {
            int status = 0;
            const pid_t done = waitpid(child, &status, WNOHANG);
            if (done == child || (done < 0 && errno != EINTR)) break;
            if (stopping_.load()) break;  // (the launcher is closing: the game is left running)
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
#endif
    }
#endif
    readGameOptions();
    if (hooks_.gameRunning) hooks_.gameRunning(false);
    mutate([&](json& s) { s["game"]["status"] = gameIdleStatus(); });
}

// ---------------------------------------------------------------------------------------------------------------------------
// Pretend flows (no network, no disk): for working on the UI and for tests of the state machine
// ---------------------------------------------------------------------------------------------------------------------------

void App::mockJob(const std::string& which) {
    // FALCON_LAUNCHER_MOCK_SPEED=0.05 plays the pretend flows twenty times faster (the tests).
    static const double speed = [] {
        const char* s = std::getenv("FALCON_LAUNCHER_MOCK_SPEED");
        return s != nullptr ? std::max(std::atof(s), 0.001) : 1.0;
    }();
    const auto wait = [&](int ms) { return sleepUnlessCancelled(std::max(1, static_cast<int>(ms * speed))); };
    if (which == "boot") {
        mutate([&](json& s) {
            s["phase"] = "setup";
            s["setup"]["error"] = nullptr;
            s["setup"]["steps"] = json::array({stepJson("runtime", kRuntimeStep), stepJson("folders", "Creating the launcher's folders"),
                                               stepJson("client", "Installing the Falcon client"), stepJson("shortcut", kShortcutStep),
                                               stepJson("finish", "Finishing up")});
        });
        for (const char* id : {"runtime", "folders", "client", "shortcut", "finish"}) {
            setStep(id, "active");
            if (!wait(350)) return;
            setStep(id, "done");
        }
        mutate([&](json& s) { s["phase"] = "signin"; });
    } else if (which == "signIn") {
        mutate([&](json& s) {
            s["auth"]["error"] = nullptr;
            s["auth"]["status"] = "waiting";
            s["auth"]["message"] = "Finish signing in in the Microsoft window.";
        });
        if (!wait(3500)) {
            mutate([&](json& s) {
                s["auth"]["status"] = "signedOut";
            });
            return;
        }
        mutate([&](json& s) {
            s["auth"]["status"] = "working";
            s["auth"]["message"] = "Checking your Minecraft account…";
        });
        wait(900);
        mutate([&](json& s) {
            s["phase"] = "home";
            s["auth"]["status"] = "signedIn";
            s["auth"]["message"] = "";
            avatar_ = mockAvatar();
            s["account"] = json{{"name", "FalconPlayer"}, {"uuid", "069a79f444e94726a5befca90e38aaf5"}, {"owns", true}, {"hasProfile", true}, {"avatar", avatar_}};
            s["game"]["status"] = "missing";
        });
    } else if (which == "launch") {
        for (int i = 0; i <= 20; ++i) {
            setGameProgress("working", {"assets", "Downloading sounds and languages", static_cast<std::uint64_t>(i) * 18'000'000, 360'000'000});
            if (!wait(150)) {
                mutate([&](json& s) { s["game"]["status"] = "missing"; });
                return;
            }
        }
        setGameProgress("working", {"start", "Starting Falcon", 0, 0});
        wait(500);
        mutate([&](json& s) { s["game"]["status"] = "running"; });
        if (hooks_.gameRunning) hooks_.gameRunning(true);
        wait(4000);
        if (hooks_.gameRunning) hooks_.gameRunning(false);
        mutate([&](json& s) { s["game"]["status"] = "ready"; });
    }
}

void App::applyMockState(const std::string& which) {
    const json steps = json::array({stepJson("runtime", "Checking the web runtime"), stepJson("folders", "Creating the launcher's folders"), stepJson("client", "Installing the Falcon client"),
                                    stepJson("shortcut", "Adding a Start menu shortcut"), stepJson("finish", "Finishing up")});
    const json owner = {{"name", "FalconPlayer"}, {"uuid", "069a79f444e94726a5befca90e38aaf5"}, {"owns", true}, {"hasProfile", true}, {"avatar", mockAvatar()}};
    mutate([&](json& s) {
        if (which == "setup") {
            s["phase"] = "setup";
            s["setup"]["steps"] = steps;
            const char* status[] = {"done", "done", "active", "pending", "pending"};
            for (int i = 0; i < 5; ++i) s["setup"]["steps"][static_cast<std::size_t>(i)]["status"] = status[i];
            s["setup"]["steps"][1]["detail"] = "C:\\Users\\you\\AppData\\Local\\Falcon";
        } else if (which == "signin" || which == "waiting" || which == "device" || which == "error" || which == "browser") {
            s["phase"] = "signin";
            if (which == "browser") {
                s["auth"]["status"] = "waiting";
                s["auth"]["browser"] = true;
                s["auth"]["url"] = "https://login.live.com/oauth20_authorize.srf";
            } else if (which == "waiting" || which == "device") {
                s["auth"]["status"] = "waiting";
                s["auth"]["message"] = "Finish signing in in the Microsoft window.";
            } else if (which == "error") {
                s["auth"]["error"] = json{{"code", "xbox_no_account"}, {"message", "This Microsoft account has no Xbox profile yet. Sign in once at xbox.com to create one, then try again."}};
            }
        } else {
            s["phase"] = "home";
            s["auth"]["status"] = "signedIn";
            s["account"] = owner;
            s["game"]["status"] = which == "missing" ? "missing" : "ready";
            if (which == "notowned") s["account"]["owns"] = false;
            if (which == "nodata") s["game"]["data"] = false;
            if (which == "noprofile") s["account"]["hasProfile"] = false;
            if (which == "installing") {
                s["game"]["status"] = "working";
                s["game"]["phase"] = "assets";
                s["game"]["label"] = "Downloading sounds and languages";
                s["game"]["done"] = 151'000'000;
                s["game"]["total"] = 360'000'000;
            }
            if (which == "running") {
                s["game"]["status"] = "running";
                s["game"]["label"] = "Falcon is running";
            }
        }
    });
}

// ---------------------------------------------------------------------------------------------------------------------------
// The Mods tab (Modrinth)
// ---------------------------------------------------------------------------------------------------------------------------

namespace {

constexpr int kModsPageSize = 20;

// How the demo mode's mods look: made up, so that nothing of Modrinth is needed to work on the page (and nobody's real mod is shown).
struct MockMod {
    const char* id;
    const char* title;
    const char* description;
    const char* author;
    long long downloads;
    const char* color;
    const char* categories;  // comma separated
};
const MockMod kMockMods[] = {
    {"mock0001", "Sample Lighting", "Soft, smooth lighting for caves and nights. A made-up mod, shown in the launcher's demo mode.", "someone", 4'200'000, "#e0a33d", "fabric,neoforge,optimization"},
    {"mock0002", "Sample Minimap", "A small map of what is round you, with waypoints. Made up for the demo mode.", "somebody", 2'750'000, "#3d8fe0", "fabric,forge,utility"},
    {"mock0003", "Sample Zoom", "Hold a key to look far away, with a smooth field of view. Made up for the demo mode.", "someone", 1'900'000, "#9b59e0", "fabric,quilt"},
    {"mock0004", "Sample Inventory Tweaks", "Sort the inventory with one click and keep tools stocked. Made up for the demo mode.", "tinker", 980'000, "#3dbd6a", "neoforge,forge,utility"},
    {"mock0005", "Sample Sounds", "Quieter footsteps and a gentler rain. Made up for the demo mode.", "sound", 410'000, "#e0603d", "fabric,decoration"},
    {"mock0006", "Sample Fog", "Fog that follows the biome you are in. Made up for the demo mode.", "someone", 233'000, "#4dc4c4", "fabric,neoforge,quilt"},
    {"mock0007", "Sample Compass", "A compass that points at your spawn and your bed. Made up for the demo mode.", "somebody", 87'000, "#c4a14d", "forge,utility"},
};

std::string mockModIcon(const MockMod& mod) {
    const std::string svg = std::string("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\"><rect width=\"64\" height=\"64\" rx=\"14\" fill=\"") + mod.color +
                            "\"/><text x=\"32\" y=\"44\" font-size=\"34\" font-weight=\"700\" font-family=\"sans-serif\" text-anchor=\"middle\" fill=\"#ffffff\">" + std::string(1, mod.title[7]) + "</text></svg>";
    return "data:image/svg+xml;base64," + base64(svg);
}

json mockSearch(const std::string& text, const std::string& loader, int offset) {
    const std::string needle = lowerCase(text);
    json hits = json::array();
    int total = 0;
    for (const MockMod& mod : kMockMods) {
        if (!needle.empty() && lowerCase(std::string(mod.title) + " " + mod.description).find(needle) == std::string::npos) continue;
        if (!loader.empty() && (std::string(",") + mod.categories + ",").find("," + loader + ",") == std::string::npos) continue;
        if (total++ < offset) continue;
        json categories = json::array();
        const std::string rest = mod.categories;
        for (std::size_t from = 0; from < rest.size();) {
            const std::size_t comma = rest.find(',', from);
            categories.push_back(rest.substr(from, comma == std::string::npos ? std::string::npos : comma - from));
            if (comma == std::string::npos) break;
            from = comma + 1;
        }
        const falcon::OptimizationVerdict verdict = falcon::judgeOptimization("", mod.title, categories.get<std::vector<std::string>>(), {});
        hits.push_back(json{{"projectId", mod.id}, {"slug", ""}, {"title", mod.title}, {"description", mod.description}, {"author", mod.author}, {"icon", mockModIcon(mod)}, {"downloads", mod.downloads}, {"categories", categories},
                            {"blocked", verdict.blocked}, {"blockedReason", verdict.reason}});
    }
    return json{{"hits", hits}, {"offset", offset}, {"limit", kModsPageSize}, {"total", total}, {"query", text}};
}

double mockSpeed() {
    static const double speed = [] {
        const char* s = std::getenv("FALCON_LAUNCHER_MOCK_SPEED");
        return s != nullptr ? std::max(std::atof(s), 0.001) : 1.0;
    }();
    return speed;
}

}  // namespace

fs::path App::modsDir() const { return dataRoot() / "mods"; }

fs::path App::modsIndexFile() const { return dataRoot() / "mods.json"; }

fs::path App::shaderpacksDir() const { return clientGameDir() / "shaderpacks"; }

fs::path App::shaderpacksIndexFile() const { return dataRoot() / "shaderpacks.json"; }

fs::path App::clientGameDir() const { return falcon::minecraftDir().value_or(dataRoot()); }

// The mods this launcher installed, as it noted them (mods.json), those whose file is still in the mods folder.
json App::loadInstalledMods() const {
    json out = json::object();
    if (options_.mock || !options_.mockState.empty()) return out;
    std::string text;
    if (!readFile(modsIndexFile(), text)) return out;
    const json index = json::parse(text, nullptr, false);
    if (!index.is_object()) return out;
    std::error_code ec;
    for (const auto& [projectId, entry] : index.items()) {
        if (!entry.is_object() || !entry.contains("file") || !entry["file"].is_string()) continue;
        if (fs::exists(modsDir() / fs::path(widen(entry["file"].get<std::string>())), ec)) out[projectId] = entry;
    }
    return out;
}

// The shader packs this launcher installed, as it noted them (shaderpacks.json), those whose file is still in the shaderpacks folder.
// Each entry carries what the Shaders page draws (name, author, whether it is an Iris pack) and `id`: the name the
// client knows the pack by (its file name), which is what Enable and Remove send back.
json App::loadInstalledShaders() const {
    json out = json::object();
    if (options_.mock || !options_.mockState.empty()) return out;
    std::string text;
    if (!readFile(shaderpacksIndexFile(), text)) return out;
    const json index = json::parse(text, nullptr, false);
    if (!index.is_object()) return out;
    const falcon::ShaderPacks packs(shaderpacksDir());
    for (const auto& [projectId, entry] : index.items()) {
        if (!entry.is_object() || !entry.contains("file") || !entry["file"].is_string()) continue;
        const std::string file = entry["file"].get<std::string>();
        const falcon::ShaderPackInfo* pack = packs.find(file);
        if (pack == nullptr) continue;  // (the file was deleted by hand: it is no longer installed)
        out[projectId] = json{{"id", pack->id},
                              {"projectId", projectId},
                              {"name", pack->name},
                              {"description", pack->description},
                              {"author", pack->author},
                              {"version", pack->version.empty() ? entry.value("version", "") : pack->version},
                              {"file", file},
                              {"icon", ""},
                              {"iris", pack->iris},
                              {"native", pack->native}};
    }
    return out;
}

json App::scanBlockedMods() const {
    json out = json::array();
    if (options_.mock || !options_.mockState.empty()) return out;
    for (const falcon::ModInfo& mod : falcon::readModsFolder(modsDir())) {
        std::vector<std::string> needs;
        for (const std::string& dependency : mod.depends) needs.push_back(dependency.substr(0, dependency.find(' ')));
        const falcon::OptimizationVerdict verdict = falcon::judgeOptimization(mod.id, mod.name, {}, needs);
        if (verdict.blocked) out.push_back(json{{"file", narrow(mod.file.filename().wstring())}, {"name", mod.name}, {"reason", verdict.reason}});
    }
    return out;
}

bool App::modsSleep(int milliseconds) {
    const int scaled = std::max(1, static_cast<int>(milliseconds * mockSpeed()));
    for (int waited = 0; waited < scaled; waited += 50) {
        if (modsCancel_.load() || stopping_.load()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min(50, scaled - waited)));
    }
    return !(modsCancel_.load() || stopping_.load());
}

void App::enqueueMods(std::function<void()> task) {
    ++modsPending_;
    {
        std::lock_guard<std::mutex> lock(modsMutex_);
        if (modsStop_) {
            --modsPending_;
            return;
        }
        modsQueue_.push_back(std::move(task));
        if (!modsThread_.joinable()) modsThread_ = std::thread([this] { modsLoop(); });
    }
    modsWake_.notify_one();
}

void App::modsLoop() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(modsMutex_);
            modsWake_.wait(lock, [this] { return modsStop_ || !modsQueue_.empty(); });
            if (modsStop_) {  // (closing: what was still waiting is dropped)
                modsPending_ -= static_cast<int>(modsQueue_.size());
                modsQueue_.clear();
                return;
            }
            task = std::move(modsQueue_.front());
            modsQueue_.pop_front();
        }
        try {
            task();
        } catch (const std::exception& e) {
            logLine(std::string("a mods task failed: ") + e.what());
        }
        --modsPending_;
    }
}

void App::answerLater(const json& id, bool ok, const json& resultOrError) {
    if (!hooks_.emit) return;
    json message = {{"id", id}, {"ok", ok}};
    message[ok ? "result" : "error"] = resultOrError;
    hooks_.emit(dump(message));
}

void App::searchModsTask(const json& id, int generation, std::string text, std::string loader, int offset) {
    // A search that a newer one has replaced (the player kept typing) is not made: the page drops its answer anyway.
    const auto superseded = [&] { return generation != modsSearchGeneration_.load() || stopping_.load(); };
    if (superseded()) return answerLater(id, true, json{{"superseded", true}});
    if (options_.mock || !options_.mockState.empty()) {
        if (!modsSleep(450)) return;
        return answerLater(id, true, mockSearch(text, loader, offset));
    }
    ModQuery query;
    query.text = text;
    query.gameVersion = options_.gameVersion;
    query.loader = loader;
    query.offset = offset;
    query.limit = kModsPageSize;
    {  // (the mods folder is the truth about what is installed: a file deleted by hand stops showing, and a restarted launcher knows)
        const json installed = loadInstalledMods();
        const json blocked = scanBlockedMods();
        mutate([&](json& s) {
            s["mods"]["installed"] = installed;
            s["mods"]["blocked"] = blocked;
        });
    }
    const auto page = modrinth_.search(query);
    if (!page) return answerLater(id, false, errorJson(page.error));
    if (superseded()) return answerLater(id, true, json{{"superseded", true}});
    std::vector<std::string> urls;
    for (const ModHit& hit : page->hits) urls.push_back(hit.iconUrl);
    const std::vector<std::string> icons = modrinth_.icons(urls);
    json hits = json::array();
    for (std::size_t i = 0; i < page->hits.size(); ++i) {
        const ModHit& hit = page->hits[i];
        hits.push_back(json{{"projectId", hit.projectId}, {"slug", hit.slug}, {"title", hit.title}, {"description", hit.description}, {"author", hit.author}, {"icon", icons[i]}, {"downloads", hit.downloads}, {"categories", hit.categories},
                            {"blocked", hit.blocked}, {"blockedReason", hit.blockedReason}});
    }
    answerLater(id, true, json{{"hits", hits}, {"offset", page->offset}, {"limit", page->limit}, {"total", page->total}, {"query", text}});
}

void App::installModTask(const json& id, std::string projectId, std::string title, std::string loader) {
    const auto finish = [&](const json& installedEntry, const Error* error) {
        mutate([&](json& s) {
            s["mods"]["busy"].erase(projectId);
            if (error == nullptr) s["mods"]["installed"][projectId] = installedEntry;
        });
        if (error != nullptr) {
            logLine("the mod " + projectId + " was not installed: " + error->code + ": " + error->message);
            answerLater(id, false, errorJson(*error));
        } else {
            answerLater(id, true, json{{"projectId", projectId}, {"file", installedEntry["file"]}, {"version", installedEntry["version"]}, {"loader", installedEntry["loader"]}});
        }
    };
    if (options_.mock || !options_.mockState.empty()) {  // (pretend: no network and no disk)
        if (!modsSleep(900)) {
            const Error closing{"cancelled", "The launcher is closing."};
            return finish(json::object(), &closing);
        }
        for (const MockMod& mod : kMockMods) {  // (the demo refuses what the real one refuses)
            if (projectId != mod.id) continue;
            std::vector<std::string> categories;
            for (std::size_t from = 0, comma = 0; comma != std::string::npos; from = comma + 1) {
                comma = std::string(mod.categories).find(',', from);
                categories.push_back(std::string(mod.categories).substr(from, comma == std::string::npos ? std::string::npos : comma - from));
            }
            const falcon::OptimizationVerdict verdict = falcon::judgeOptimization("", mod.title, categories, {});
            if (verdict.blocked) {
                const Error blockedError{"optimization_mod", verdict.reason};
                return finish(json::object(), &blockedError);
            }
        }
        const json entry = {{"title", title}, {"version", "1.0.0"}, {"file", "sample-" + projectId + "-1.0.0.jar"}, {"loader", loader.empty() ? "fabric" : loader}};
        return finish(entry, nullptr);
    }
    // Optimization mods are not installed (not compatible with Falcon, and never will be): asked again here, whatever the page showed.
    const auto project = modrinth_.vetProject(projectId);
    if (!project) {
        const Error error = project.error;
        return finish(json::object(), &error);
    }
    if (project->blocked) {
        logLine("the mod " + projectId + " was refused: " + project->reason);
        const Error refused{"optimization_mod", project->reason};
        return finish(json::object(), &refused);
    }
    const auto file = modrinth_.chooseFile(projectId, options_.gameVersion, loader);
    if (!file) {
        const Error error = file.error;
        return finish(json::object(), &error);
    }
    const auto needs = modrinth_.vetDependencies(*file, title);
    if (!needs) {
        const Error error = needs.error;
        return finish(json::object(), &error);
    }
    if (needs->blocked) {
        logLine("the mod " + projectId + " was refused: " + needs->reason);
        const Error refused{"optimization_mod", needs->reason};
        return finish(json::object(), &refused);
    }
    mutate([&](json& s) { s["mods"]["busy"][projectId] = "Downloading " + file->filename + "…"; });
    const auto done = modrinth_.install(*file, title.empty() ? projectId : title, modsDir(), modsCancel_);
    if (!done) {
        const Error error = done.error;
        return finish(json::object(), &error);
    }
    // Noted, so that the page can say "Installed" next time (the folder itself is the truth: a file that was deleted by hand stops showing).
    std::string text;
    json index = readFile(modsIndexFile(), text) ? json::parse(text, nullptr, false) : json::object();
    if (!index.is_object()) index = json::object();
    const json entry = {{"title", done->title}, {"version", done->versionNumber}, {"file", done->file}, {"loader", done->loader}};
    if (index.contains(projectId) && index[projectId].is_object() && index[projectId].value("file", "") != done->file) {
        std::error_code ec;
        fs::remove(modsDir() / fs::path(widen(index[projectId].value("file", ""))), ec);  // (an older version of the same mod: replaced, not kept beside it)
    }
    index[projectId] = entry;
    writeFileAtomic(modsIndexFile(), dump(index));
    finish(entry, nullptr);
}

// Shader pack tasks ---------------------------------------------------------------

void App::searchShadersTask(const json& id, std::string text) {
    if (options_.mock || !options_.mockState.empty()) {
        if (!modsSleep(450)) return;
        return answerLater(id, true, mockShaderSearch(text));
    }
    ShaderQuery query;
    query.text = text;
    query.gameVersion = options_.gameVersion;
    query.offset = 0;
    query.limit = kModsPageSize;  // same page size as mods
    {  // (the shaderpacks folder is the truth about what is installed)
        const json installed = loadInstalledShaders();
        mutate([&](json& s) { s["shaders"]["installed"] = installed; });
    }
    const auto page = modrinth_.searchShaders(query);
    if (!page) return answerLater(id, false, errorJson(page.error));
    std::vector<std::string> urls;
    for (const ShaderListing& hit : page->hits) urls.push_back(hit.iconUrl);
    const std::vector<std::string> icons = modrinth_.icons(urls);
    json hits = json::array();
    for (std::size_t i = 0; i < page->hits.size(); ++i) {
        const ShaderListing& hit = page->hits[i];
        hits.push_back(json{{"projectId", hit.projectId}, {"slug", hit.slug}, {"title", hit.title}, {"description", hit.description}, {"author", hit.author}, {"icon", icons[i]}, {"downloads", hit.downloads}, {"categories", hit.categories}});
    }
    answerLater(id, true, json{{"hits", hits}, {"offset", page->offset}, {"limit", page->limit}, {"total", page->total}, {"query", text}});
}

void App::installShaderTask(const json& id, std::string projectId, std::string title) {
    const bool mock = options_.mock || !options_.mockState.empty();
    const auto finish = [&](const json& installedEntry, const Error* error) {
        mutate([&](json& s) {
            s["shaders"]["busy"].erase(projectId);
            if (error == nullptr) {
                // The folder is the truth: read it back so the card shows the pack's own name/author/iris.
                if (mock) s["shaders"]["installed"][projectId] = installedEntry;
                else s["shaders"]["installed"] = loadInstalledShaders();
            }
        });
        if (error != nullptr) {
            logLine("the shader pack " + projectId + " was not installed: " + error->code + ": " + error->message);
            answerLater(id, false, errorJson(*error));
        } else {
            answerLater(id, true, json{{"projectId", projectId}, {"file", installedEntry.value("file", "")}, {"version", installedEntry.value("version", "")}});
        }
    };
    if (mock) {
        if (!modsSleep(900)) {
            const Error closing{"cancelled", "The launcher is closing."};
            return finish(json::object(), &closing);
        }
        const std::string file = "sample-" + projectId + "-1.0.0.zip";
        const json entry = {{"id", file},          {"projectId", projectId},
                            {"name", title.empty() ? projectId : title}, {"description", "Mock shader pack."},
                            {"author", "Mock Author"}, {"version", "1.0.0"},
                            {"file", file},         {"icon", ""},
                            {"iris", true},         {"native", false}};
        return finish(entry, nullptr);
    }
    const auto project = modrinth_.vetProject(projectId);
    if (!project) {
        const Error error = project.error;
        return finish(json::object(), &error);
    }
    // Shader packs are not blocked like optimization mods
    // Shader packs are .zip files. They seldom care about the game version and are often not listed under the newest one: then the newest pack of any version.
    auto file = modrinth_.chooseFile(projectId, options_.gameVersion, "", ".zip");
    if (!file && file.error.code == "no_file") file = modrinth_.chooseFile(projectId, "", "", ".zip");
    if (!file) {
        const Error error = file.error;
        return finish(json::object(), &error);
    }
    // No dependency checking for shader packs
    mutate([&](json& s) { s["shaders"]["busy"][projectId] = "Downloading " + file->filename + "…"; });
    const auto done = modrinth_.install(*file, title.empty() ? projectId : title, shaderpacksDir(), modsCancel_);
    if (!done) {
        const Error error = done.error;
        return finish(json::object(), &error);
    }
    std::string text;
    json index = readFile(shaderpacksIndexFile(), text) ? json::parse(text, nullptr, false) : json::object();
    if (!index.is_object()) index = json::object();
    const json entry = {{"title", done->title}, {"version", done->versionNumber}, {"file", done->file}};
    if (index.contains(projectId) && index[projectId].is_object() && index[projectId].value("file", "") != done->file) {
        std::error_code ec;
        fs::remove(shaderpacksDir() / fs::path(widen(index[projectId].value("file", ""))), ec);
    }
    index[projectId] = entry;
    writeFileAtomic(shaderpacksIndexFile(), dump(index));
    finish(entry, nullptr);
}

void App::removeShaderTask(const json& id, std::string packId) {
    falcon::ShaderPacks shaderPacks(shaderpacksDir());
    if (shaderPacks.find(packId) == nullptr) {
        answerLater(id, false, errorJson(Error{"not_found", "No shader pack called " + packId + "."}));
        return;
    }
    std::string error;
    if (!shaderPacks.remove(packId, error)) {
        answerLater(id, false, errorJson(Error{"remove_failed", error}));
        return;
    }
    // Forget it in the index too (the entry is keyed by Modrinth project, not by the file it removed).
    std::string text;
    json index = readFile(shaderpacksIndexFile(), text) ? json::parse(text, nullptr, false) : json::object();
    if (index.is_object()) {
        for (auto it = index.begin(); it != index.end();) {
            if (it->is_object() && it->value("file", "") == packId) it = index.erase(it);
            else ++it;
        }
        writeFileAtomic(shaderpacksIndexFile(), dump(index));
    }
    const json installed = loadInstalledShaders();
    mutate([&](json& s) { s["shaders"]["installed"] = installed; });
    answerLater(id, true, json{});
}

// Helper for mock shader search
struct MockShader {
    std::string title;
    std::string slug;
    std::string description;
    std::int64_t downloads;
    std::string iconUrl;
};

json App::mockShaderSearch(const std::string& text) const {
    // Return a few mock shader packs
    json hits = json::array();
    const std::vector<MockShader> mockShaders = {
        {"Complementary Shaders", "complementary_shaders", "A beautiful shader pack with realistic lighting and shadows.", 125000, "https://example.com/icon.png"},
        {"BSL Shaders", "bsl_shaders", "High quality shader pack with customizable options.", 98000, "https://example.com/icon2.png"},
        {"SEUS PTGI", "seus_ptgi", "Path traced global illumination for Minecraft.", 87000, "https://example.com/icon3.png"},
    };
    for (const auto& s : mockShaders) {
        if (!text.empty() && s.title.find(text) == std::string::npos && s.slug.find(text) == std::string::npos) continue;
        json entry;
        entry["projectId"] = s.slug;
        entry["slug"] = s.slug;
        entry["title"] = s.title;
        entry["description"] = s.description;
        entry["author"] = "Mock Author";
        entry["icon"] = "";
        entry["downloads"] = s.downloads;
        entry["categories"] = json::array({"shader"});
        hits.push_back(std::move(entry));
    }
    return json{{"hits", hits}, {"offset", 0}, {"limit", 12}, {"total", static_cast<int>(hits.size())}, {"query", text}};
}

}  // namespace launcher
