# Falcon for Android

Full 1:1 Android port of **Falcon Launcher** and the bundled **Falcon C++20 Minecraft: Java Edition (26.4) client**, with customizable PojavLauncher / Fold Craft / Zalith-style on-screen touch controls.

## What's Included

- **1:1 Falcon Launcher UI & Core**:
  - Identical React UI (`launcher/ui`) running inside Android System WebView, backed by the full C++20 launcher core (`launcher/src/app.cpp`, Microsoft OAuth, Mojang asset downloader, Modrinth Mods & Shaders browser, Logs viewer, Settings).
  - In-app Microsoft OAuth sign-in dialog (`https://login.live.com/oauth20_desktop.srf`).
  - Mbed TLS 3.6.4 with bundled Mozilla CA certificates (zero external OpenSSL dependency on device).
- **Bundled Native Falcon C++20 Client (`libfalcon_android.so`)**:
  - Runs in an isolated `:game` process (`GameActivity`) for clean static state across launches and crash isolation.
  - **OpenGL ES 3.0+** renderer via EGL with automatic GLSL 330 core → GLSL 300 es translation, **Vulkan** renderer (`VK_KHR_android_surface`), and **Software (CPU)** fallback (`ANativeWindow_lock`).
  - Native Android audio via miniaudio (AAudio + OpenSL ES), native Logcat + crash backtraces, Android DNS SRV server pinger, and WebAssembly (wasm3) + JVM mod support.
- **Full Customizable Touch Controls**:
  - **Movement**: 8-way sliding D-Pad OR smooth Analog Thumbstick (switchable live).
  - **Actions**: `PRI` (Break/Attack) & `SEC` (Place/Use) with **pass-through camera drag**, `JUMP`, toggleable `SNEAK` & `SPRINT`, `INV`, `Q` (Drop), `F` (Offhand Swap).
  - **Top Utility Bar**: `ESC`, `CHAT` (auto-opens soft keyboard), `TAB`, `F3`, `F5`, `KB` (Soft Keyboard), `MOUSE` (Virtual Mouse / Direct Touch toggle), `⚙` (In-game quick controls menu).
  - **Interactive 9-slot Hotbar**: Tap slots 1–9 directly or swipe left/right to scroll.
  - **Menus & Inventory**: Choose between Direct Touch (Bedrock-style) or Virtual Mouse trackpad mode, plus `L-CLK`, `R-CLK`, `SHIFT` (quick-move), and scroll buttons.
  - **Visual Controls Editor**: Drag, resize, add, delete, rebind any GLFW key or mouse button, and switch between presets (*Default Pojav/FCL*, *Modern Thumbstick*, *PvP 4-Finger Claw*).
  - **Peripherals**: Full hardware USB/Bluetooth keyboard, mouse, and dual-stick gamepad support.

## Building

### Prerequisites
- Android Studio Ladybug+ (or CLI Android SDK with **API 35**, **NDK `27.2.12479018`**, **CMake `3.22.1`**)
- JDK 17+
- Optional: Node.js 20+ (only needed if you modify `launcher/ui/src/`; a prebuilt `android/app/src/main/assets/launcher/index.html` is already included)

### Build with Android Studio
1. Open the `android/` directory in Android Studio.
2. Select the `app` configuration and click **Run** or **Build → Build APK(s)**.

### Build from Command Line
```bash
# Optional: rebuild the Launcher React UI if you edited launcher/ui/src/
(cd launcher/ui && npm install && npm run build)

# Build APK (default: arm64-v8a + x86_64)
cd android
gradle assembleDebug

# Fast single-ABI device build (arm64-v8a only)
gradle assembleRelease -PfalconAbis=arm64-v8a
```

## Game Data Location on Device

All launcher and client files are stored in the app's external files folder so you can manage saves, mods, resourcepacks, shaderpacks, and logs easily:
```text
Android/data/com.falcon.launcher/files/
├── minecraft/          # saves, mods, resourcepacks, shaderpacks, screenshots, falcon_options.txt
├── game/               # Mojang assets & version data tables
├── logs/               # launcher.log, latest.log, crash reports
├── android_settings.json
└── touch_controls.json
```
