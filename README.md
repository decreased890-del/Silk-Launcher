<div align="center">

<img src="launcher/ui/src/assets/silk-logo.png" alt="Silk Launcher Logo" width="160" />

# Silk Launcher

**A high-performance Android & cross-platform Minecraft: Java Edition launcher powered by the native C++20 Falcon Engine.**

[![Downloads](https://img.shields.io/github/downloads/decreased890-del/Silk-Launcher/total?style=for-the-badge&logo=github&label=Downloads&color=6366f1)](https://github.com/decreased890-del/Silk-Launcher/releases)
[![Discord](https://img.shields.io/badge/Discord-Join%20Community-5865F2?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/cNhGmbjBzX)
[![Android APK CI](https://img.shields.io/github/actions/workflow/status/decreased890-del/Silk-Launcher/android.yml?style=for-the-badge&logo=android&label=Android%20APK)](https://github.com/decreased890-del/Silk-Launcher/actions)
[![Version](https://img.shields.io/badge/Version-v1.8.1-0ea5e9?style=for-the-badge)](https://github.com/decreased890-del/Silk-Launcher/releases)
[![License](https://img.shields.io/badge/License-Apache%202.0%20%2B%20PolyForm%20Shield-ef4444?style=for-the-badge)](./LICENSE)

[Join our Discord](https://discord.gg/cNhGmbjBzX) · [Download Releases](https://github.com/decreased890-del/Silk-Launcher/releases) · [Report Issues](https://github.com/decreased890-del/Silk-Launcher/issues)

</div>

---

## ✨ What We Have Done & Added

Silk Launcher transforms the native C++20 Falcon engine into a complete, mobile-first Minecraft: Java Edition experience for Android (`arm64-v8a` & `x86_64`) alongside desktop builds, packed with features engineered for speed, visual quality, and customization:

### 📱 Full Android Native Port & Liquid Glass Launcher UI
- **1:1 Native Android Engine (`sl.as.silklauncher`)**: Bundled `libfalcon_android.so` running in an isolated `:game` process for clean lifecycle management and crash resilience, powered by Mbed TLS with bundled CA certificates and native Android audio (AAudio / OpenSL ES).
- **16:9 Fullscreen Liquid Glass UI**: Sleek React/WebView launcher with Home, Mods, Shaders, Skins, Wallpapers, Controls, Logs, and Settings pages.
- **Custom Skins, Capes & Live Wallpapers**: Upload custom PNG skins and capes, switch accounts effortlessly, and personalize your launcher background with custom images or native HD **MP4 live video wallpapers**.
- **Version Manager & Modrinth Integration**: Switch Minecraft versions, browse and install Modrinth mods and shader packs, and inspect live client logs without leaving the app.

### 🎨 Android Shader Packs, Vulkan & Graphics Engine
- **Multi-Backend Rendering**: Supports **OpenGL ES 3.2** (via EGL), **Vulkan** (`VK_KHR_android_surface`), and a **Software CPU** fallback.
- **GLSL ES 3.00 Shader Pack Pipeline**: Automatic GLSL 330/430 → GLSL ES 3.00 translation for OptiFine/Iris shader packs on mobile GPUs (including Mali, Adreno, and PowerVR), stripping desktop-only `uniform` initializers (`S0052`), rewriting unsized array constructors, sanitizing GLES3 FBO formats, auto-selecting OpenGL when shader packs are active, and resolving `.zip` shader pack names seamlessly.
- **Distant Horizons–Style LODs & Superflat Horizon**: Priority-scheduled multi-threaded LOD quadtree renderer tuned for mobile memory budgets, Android sky-before-LODs depth fix, unified 72%/28% far-only horizon haze across real chunks and LODs, and a dedicated **Superflat LOD horizon plane** so distant terrain stays crisp even at low render distances.

### 🌍 Universal Vanilla Java Worlds & Gameplay Parity
- **Vanilla Anvil `.mca` World Support**: Thread-safe `AnvilRegionStore` reader, vanilla `level.dat` player seed/position import, and atomic `GameType` gamemode persistence so your Survival/Creative worlds load and save reliably.
- **Vanilla Combat, Items & Mobs**: Native `32×32` held spear textures, upright 3D shields, Mace & Wind Charge mechanics, animated chests, modern 1.14+ villager skins, smooth vanilla mob speeds and animations (including sheep grazing), and authentic vanilla Skeleton/Stray/Bogged bow draw and cooldown cadence.

### 🎮 Silk In-Game Overlay Hub & Pro Touch Controls
- **6-Tab Silk In-Game Overlay**: Draggable floating in-game hub with live controls for **Performance**, **World**, **Shaders**, **Controls**, **Recorder** (built-in `GameRecorderService` screen recording), and **Extras**.
- **Visual Touch Controls Editor & Layout Importer**: Drag, resize, add, delete, and rebind any key or mouse action; switch between sliding D-Pad and smooth Analog Thumbstick; import **Horizon / Goy / PojavLauncher / FCL** touch control layouts 1:1; plus full USB/Bluetooth keyboard, mouse, and dual-stick gamepad support.

---

## 🚀 What Is Coming in the Future (Roadmap)

We are actively pushing Silk Launcher forward with major upcoming milestones:

- **Expanded Mobile Shader Pack Compatibility**: Broader out-of-the-box support for popular OptiFine/Iris packs (Complementary, BSL, Sildur's, MakeUp, Photon) on Mali and Adreno GPUs, plus mobile-tuned performance presets and shadow/composite quality sliders.
- **Next-Gen Vulkan & Chunk Streaming Optimizations**: Even faster multi-threaded chunk generation, lower RAM usage on 3–4 GB devices, smoother frame pacing, and Vulkan shader pipeline enhancements.
- **Deeper Modding Ecosystem**: Expanded Fabric/WASM/JVM mod compatibility, one-tap modpack profiles, and smarter dependency resolution inside the Mods browser.
- **Multiplayer & Social Polish**: Improved server list management, faster server pinging, smoother multiplayer movement/entity sync, and richer chat & scoreboard ergonomics on mobile.
- **Enhanced Controls & Accessibility**: Per-profile touch layouts, gyro/aim-assist options, improved gamepad UI navigation, and refined inventory drag-and-drop gestures.
- **Cloud Profiles & World Backups**: Easy world import/export tools, automated backup snapshots, and streamlined OTA launcher updates.

---

## 💬 Community & Support

Join the official **Silk Launcher Discord** for releases, test builds, shader/control presets, bug reports, feature suggestions, and fork/distribution inquiries:

👉 **Discord Server:** [https://discord.gg/cNhGmbjBzX](https://discord.gg/cNhGmbjBzX)

---

## 📜 License & Fork / Distribution Policy

This project is licensed under **Apache License 2.0 + PolyForm Shield 1.0.0** (see [`LICENSE`](./LICENSE) for the complete terms):

- Upstream **Falcon** components remain licensed under the **Apache License, Version 2.0** in full compliance with upstream terms.
- All **Silk Launcher** additions, Android port code, UI, branding, and modifications are governed by **PolyForm Shield 1.0.0** and the repository owner's distribution policy.
- **⚠️ Fork & Distribution Permission Required**: If anyone wishes to **fork, redistribute, re-upload, or create a derivative distribution** of Silk Launcher, you **must first obtain explicit permission from the rightful owner of this repository** by joining the official Discord server: **[https://discord.gg/cNhGmbjBzX](https://discord.gg/cNhGmbjBzX)**.

---

## 🙏 Credits & Upstream Attribution — About Falcon

Silk Launcher is proudly built as a fork of **[Falcon](https://github.com/itarqos5/Falcon)** (the native Falcon Launcher and C++20 Minecraft: Java Edition client), originally created and engineered by **[itarqos5](https://github.com/itarqos5)**. Falcon is an extraordinary from-scratch C++20 reimplementation of Minecraft: Java Edition paired with a fast, statically linked native launcher—designed to deliver genuine Java Edition gameplay at a fraction of the memory footprint and startup time of the traditional JVM client. Under the hood, itarqos5's Falcon brings together a remarkably complete native architecture: a faithful chunk, biome, cave, and structure world generator; a high-speed Distant Horizons–style quadtree Level-of-Detail (LOD) renderer capable of drawing sweeping horizons across hundreds of chunks; dual OpenGL and Vulkan graphics backends alongside an Iris/OptiFine-compatible shader pack pipeline; native Minecraft: Java Edition networking and multiplayer protocol support; a full entity, mob AI, combat, redstone/container, and audio engine; and a lightweight native launcher with Microsoft authentication and Modrinth integration. Silk Launcher would not exist without the immense technical foundation, vision, and craftsmanship that [itarqos5](https://github.com/itarqos5) poured into [Falcon](https://github.com/itarqos5/Falcon)—our goal with Silk Launcher is to carry that incredible C++20 engine onto Android and mobile devices while honoring and crediting the original upstream project every step of the way.
