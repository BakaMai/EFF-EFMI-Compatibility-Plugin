# EFF-EFMI-Compatibility-Plugin v1.3.0

🌐 **[中文说明文档 (README.md)](./README.md)**

**Seamless DX11 Coexistence Bridge for EFF + EFMI (XXMI / 3DMigoto), Engine-Level Force `LOD0` Locker & Unified Live GUI UID Hider for *Arknights: Endfield***  
**Fixes EFF `Ins` Control Panel Crash · Protects 3DMigoto `res_width` / `res_height` · Eliminates Distant EFMI Low-Poly Downgrades & `LOD2` Vanishing · All Controlled in One `HOME` Panel!**

> [!IMPORTANT]
> **DirectX 11 Only**: **EFMI (XXMI / 3DMigoto) runs exclusively on DirectX 11 (`-force-d3d11`)** and does not support Vulkan. Always launch the game via **XXMI Launcher** in DX11 mode; this plugin is loaded automatically via EFF's `d3dcompiler_47.dll` proxy loader in the game root.

---

## ✨ What's New in v1.3.0

- **🌟 Built-in 3-Mode Engine-Level Force `LOD0` Locker Integrated into the Single-Page `HOME` Panel (`v1.3.0`)**:
  - **Zero Edits Required on Existing EFMI Mods**: Intercepts distance-based LOD downgrades right at the **IL2CPP / HyperGryph Render Pipeline (`HGCullingSystem` + `BaseModelComponent` + `BaseModelViewPart` + `NPCAvatar`)** source. Every existing EFMI character/weapon mod stays locked to full high-poly `LOD0` meshes and complete bone matrices at any distance — completely eliminating `LOD1` downgrades and characters vanishing into thin air at `LOD2`!
  - **Smooth 3-Segment Capsule Selector right inside the `HOME` Panel (1-Frame Live Sync)**:
    - ⚪ **`Off` (`lod_mode=0`, Default on fresh install)**: Preserves vanilla distance-based LOD switching with zero extra GPU load;
    - 🟢 **`Char` (`lod_mode=1`, Recommended)**: Locks **Playable Characters / Squadmates / Dijiang Hub Operators / NPCs / Enemies / Weapons** to `LOD0` while keeping world terrain, foliage, rocks, and buildings on normal LOD for optimal FPS;
    - 🟡 **`All` (`lod_mode=2`, Global Ultra)**: Calls `HGRenderPipeline.EnableForceLOD0()` to lock characters AND distant rocks, trees, and buildings across the entire scene to `LOD0`.
  - **💃 Distant Cloth Physics & Facial Morphs (`keep_far_cloth_face=1`)**: Keeps `BeyondCloth` hair/skirt physics and facial expressions active on distant operators and NPCs whenever `LOD0` locking is enabled.
- **🎨 Unified Single-Page Anti-Aliased Control Panel (Zero Tabs · Zero DX11 · Zero Extra Hotkeys)**:
  - Press **`HOME`** to access **Force LOD0 3-mode selector + Distant Cloth/Face switch + all 6 UID/Card switches + Panel Hotkey recorder + Bilingual (`中文 / EN`) toggle** on a single clean page — no scattered companion DLLs or extra hotkeys needed.
  - Rendered purely via **Win32 `WS_EX_LAYERED` + `ULW_ALPHA` analytical SDF compositing** (created hidden at startup so XXMI Launcher's `Games.exe` launch handshake is 100% undisturbed; zero DirectX 11, zero SwapChain, zero `WndProc` hook).
- **🛡️ Marathon-Hardened 24h+ Stability**:
  - Uses **`il2cpp_gchandle_new_weakref` weak handles** for both UI text nodes and 3D character/NPC tracking (freely collected by Unity's Boehm GC across scene transitions with zero leaks), strict main-thread entry gating, and hardware SEH / `VirtualQuery` memory validation.

---

## 🎯 Four Major Pain Points Solved in One DLL

When running ***Arknights: Endfield*** in **DX11 mode (`-force-d3d11`)** via XXMI Launcher with **EFMI (3DMigoto)** and **[EFF](https://github.com/ssice-a/EFF)**:

1. **🛠️ Fixes EFF's `Ins` Control Panel Not Opening (Silent `dcomp.dll` Crash)**
   - Isolates `eff.dll`'s UI thread so EFF's popup panel renders on an unwrapped native swap chain and coexists side-by-side with this plugin's `HOME` panel.
2. **🖥️ Prevents EFMI Mod GUI Menus (`res_width` / `res_height`) from Blowing Up in Size**
   - Keeps 3DMigoto's `res_width` and `res_height` locked to your true game resolution (e.g., `3840×2160` / `2560×1440`).
3. **🔭 Eliminates Distant EFMI Low-Poly Downgrades & `LOD2` Character Vanishing**
   - Locks character, operator, NPC, and weapon `LODGroup`s + `ArtTags` to `LOD0` on the CPU before D3D11 submission.
4. **🛡️ Conflict-Free 6-Channel Live UID / Name Hider**
   - Non-destructively toggles **Bottom-Right UID**, **Network Ping (ms)**, **ESC Menu UID/Name**, and **Business Card UID/Name** in 1 frame.

---

## 📦 Installation & Usage (2 Steps)

> [!WARNING]
> 1. **Remove / uninstall** the legacy shader-based **`Hide UI＆UID`** mod from `EFMI\Mods` ([GameBanana #657915](https://gamebanana.com/mods/657915), which leaks UIDs under high ping, removes the Ping display, and degrades FPS).
> 2. If you previously placed an older **`applepie_manager.dll`** or standalone **`EFMI-ForceLOD0.dll`** inside `<GameRoot>\plugin\`, delete them — all features are now unified inside `hide_uid.dll`!

**Installation Steps:**
1. Download the latest archive from **[Releases](https://github.com/BakaMai/EFF-EFMI-Compatibility-Plugin/releases)**.
2. Extract `hide_uid.dll` and `hide_uid.ini` into **`<GameRoot>\plugin\`**:

```text
Arknights Endfield/                 (Game root containing Endfield.exe)
├── d3dcompiler_47.dll              <-- EFF's proxy loader (auto-loads plugin\*.dll)
└── plugin/
    ├── hide_uid.dll                <-- ✨ This unified plugin (Bridge + UID Hider + Force LOD0)
    ├── hide_uid.ini                <-- ✨ Config file (auto-saved by HOME panel)
    ├── eff.dll                     <-- EFF core runtime (optional)
    ├── eff.ini
    └── mods/                       <-- EFF mod packages
```

**In-Game Controls:**
- Press **`HOME`** (customizable at the bottom of the panel) to open/close the **EFF · EFMI Control Panel** (drag header to move; `Esc` to close).
- Click **`[ Char ]`** (recommended) or **`[ All ]`** in the top **Force High-Poly LOD0** card to lock `LOD0` live in **1 frame**!

---

## ⚙️ Configuration (`plugin/hide_uid.ini`)

Upgrading from an older `hide_uid.ini` automatically preserves all your existing settings and appends the new `[lod]` section:

| Section | Key | Default | Description |
| :--- | :--- | :---: | :--- |
| **`[gui]`** | `toggle_key` | **`HOME`** | Hotkey to open/close the GUI panel in-game (`HOME`, `END`, `F9`, `Ctrl+HOME`; set `NONE` to disable) |
| **`[gui]`** | `language` | **`zh`** | Panel UI language: `zh` (Chinese) / `en` (English) |
| **`[lod]`** | `lod_mode` | **`0`** | Force `LOD0` mode: `0` = **Off (Default)**, `1` = **Character/NPC/Weapon `LOD0` Only (Recommended)**, `2` = **Global Ultra `LOD0` (Characters + World)** |
| **`[lod]`** | `keep_far_cloth_face` | **`1`** | Keep distant NPC/operator `BeyondCloth` physics & facial expressions active when `LOD0` is enabled (`1` = On, `0` = Mesh/bones only) |
| **`[uid]`** | `hide_uid` | **`1`** | **Hide** bottom-right watermark UID |
| **`[uid]`** | `hide_ping` | **`0`** | **Keep visible** bottom-right network latency (Ping ms) |
| **`[uid]`** | `hide_menu_uid` | **`1`** | **Hide** ESC pause menu UID (`ManagerNumber`) |
| **`[uid]`** | `hide_menu_name` | **`0`** | **Keep visible** ESC pause menu player nickname |
| **`[uid]`** | `hide_card_uid` | **`1`** | **Hide** profile / business card UID (`PlayerUidTxt`) |
| **`[uid]`** | `hide_card_name` | **`1`** | **Hide** profile / business card nickname |
| **`[eff]`** | `fix_eff_panel` | **`1`** | **Enable** EFF `Ins` panel crash fix & 3DMigoto `res_width` / `res_height` resolution protection |

---

## 🛠️ Building from Source

MinHook C sources are vendored under `deps/minhook` with zero external dependencies. Build with either **Visual Studio (MSVC `cl.exe`)** or **[Zig](https://ziglang.org/) (`zig cc`)**:

```bat
build.bat
```

Output binary: `plugin\hide_uid.dll`

---

## 🙏 Credits & License

- **[ssice-a/EFF](https://github.com/ssice-a/EFF)** — Endfield resource modding framework & plugin ecosystem.
- **[zonemodAE/ApplepieManager](https://github.com/zonemodAE/ApplepieManager)** — Original 3-layer IL2CPP UID text suppression & control panel design inspiration (`il2cpp_text_scanner.h`).
- **[bo3b/3Dmigoto](https://github.com/bo3b/3Dmigoto) & [SpectrumQT/EFMI](https://github.com/SpectrumQT/EFMI-Package)** — 3DMigoto / XXMI / EFMI framework.
- **[TsudaKageyu/minhook](https://github.com/TsudaKageyu/minhook)** — Minimalistic x86/x64 API Hooking Library (BSD-2-Clause License).

Licensed under the **[GNU Affero General Public License v3.0 (AGPL-3.0)](./LICENSE)**.
