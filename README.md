# EFF-EFMI-Compatibility-Plugin v1.3.0

🌐 **[English Documentation (README.EN.md)](./README.EN.md)**

**《明日方舟：终末地》(Arknights: Endfield) DX11 模式下 EFF 与 EFMI (XXMI / 3DMigoto) 完美共存桥接插件 · 引擎级远距高模 `LOD0` 锁定 · 零冲突单页全览式 UID 隐藏控制面板**  
**修复 EFF `Ins` 控制面板崩溃 · 保护 3DMigoto `res_width` / `res_height` · 根治 EFMI 角色拉远变低模与 `LOD2` 人间蒸发 · 按 `HOME` 一屏掌控全部开关！**

> [!IMPORTANT]
> **渲染模式说明**：**EFMI (XXMI / 3DMigoto) 仅支持在 DirectX 11 (`-force-d3d11`) 模式下运行**（不支持 Vulkan）。请始终通过 **XXMI Launcher** 以 DX11 模式启动游戏，本插件由游戏根目录的 EFF 代理加载器 (`d3dcompiler_47.dll`) 自动挂载。

---

## ✨ v1.3.0 重大更新亮点 & 核心特性

- **🌟 新增三档引擎级「远距高模 `LOD0` 锁定」并深度整合进 `HOME` 单页控制面板（`v1.3.0`）**：
  - **零改动拯救所有现成 EFMI Mod**：直接在 **IL2CPP / 鹰角渲染管线 (`HGCullingSystem` + `BaseModelComponent` + `BaseModelViewPart` + `NPCAvatar`)** 源头阻断距离降级，硬盘上任何现成 EFMI Mod（即使原作者未做 `LOD1 / LOD2`）无需修改一行 `.ini`，拉到百米开外依然保持满血 `LOD0` 高模与完整骨骼，彻底终结远处变低模与 `LOD2` 角色凭空消失！
  - **`HOME` 面板顶部三档丝滑胶囊一键切换（1 帧即时刷新）**：
    - ⚪ **`关闭` (`lod_mode=0`，全新安装默认)**：保持游戏原生多级 LOD 距离切换，对低配机器零额外负担；
    - 🟢 **`角色` (`lod_mode=1`，强烈推荐)**：仅将 **主角 / 编队队友 / 帝江号干员 / NPC / 敌人 / 武器** 锁死 `LOD0`，而地形、山石、草木、工厂建筑保持原生 LOD，人物精细度拉满且兼顾帧率；
    - 🟡 **`全景` (`lod_mode=2`，钞能力截图档)**：调用鹰角管线原生 `EnableForceLOD0()`，连远景山石、树木与建筑也全部强制最高精度 `LOD0`。
  - **💃 远距物理与表情常驻 (`keep_far_cloth_face=1`)**：开启 `LOD0` 锁定时自动放行远处干员/NPC 的裙摆发丝物理 (`BeyondCloth`) 与眨眼表情更新，拒绝远处僵硬木偶。
- **🎨 单页全览式真透明抗锯齿控制面板（零翻页 · 零 DX11 · 零额外快捷键）**：
  - 按 **`HOME`** 即可在一个页面同时掌控 **LOD0 三档切换 + 远距物理开关 + 6 项 UID/名片独立开关 + 面板热键录制 + 中英双语切换**，告别东一块西一块的零散插件与快捷键冲突。
  - 采用纯 **Win32 `WS_EX_LAYERED` + `ULW_ALPHA` 亚像素 SDF 自绘**（启动期隐藏不干扰 XXMI Launcher 官方启动器握手检测；零 DirectX 11、零 SwapChain、零 `WndProc` 钩子），在 **Windows 10 / 11** 下均具备丝滑透明圆角，且物理上绝不污染 3DMigoto 的 `res_width` / `res_height`。
- **🛡️ 24h+ 挂机马拉松级稳定性加固**：
  - 全链路采用 `il2cpp_gchandle_new_weakref` **弱引用句柄**追踪 UI 节点与 3D 角色实例（切图后随 Unity Boehm GC 自动释放，零内存泄漏），配合主线程入口直通门禁与硬件 SEH / `VirtualQuery` 内存页保护，稳态挂机 **0 锁竞争、0 字节 GC 垃圾分配**。

---

## 🎯 四大核心痛点一站式解决

当你在 **DX11 模式 (`-force-d3d11`)** 下通过 XXMI Launcher 启动游戏使用 **EFMI (3DMigoto)** 与 **[EFF](https://github.com/ssice-a/EFF)** 时，本插件一次性解决四大痛点：

1. **🛠️ 修复按 `Ins` 无法呼出 EFF 控制面板（底层 `dcomp.dll` 静默崩溃）**
   - 对 `eff.dll` 面板专属线程进行 3DMigoto TLS 隔离直通，游戏内按 `Ins` 秒弹 `EFF Mod 按键控制` 悬浮窗，可与本插件 `HOME` 面板左右并排同屏开启。
2. **🖥️ 根治 EFMI Mod GUI 菜单（依赖 `res_width` / `res_height`）巨大化变形**
   - 隔离 EFF `604×640` 合成交换链，且本插件面板零 SwapChain，确保 `res_width` / `res_height` 永远锁定游戏真实渲染分辨率（如 `3840×2160` / `2560×1440`）。
3. **🔭 根治 EFMI 角色拉远变低模、`LOD0 ↔ LOD1` 闪烁黑块与 `LOD2` 人物凭空消失**
   - 在 CPU 引擎侧直接锁死角色/干员/武器 `LOD0` 高模与全量骨骼矩阵，帝江号大厅对面与大世界远处的 Mod 角色全程清晰在线。
4. **🛡️ 内置 6 通道非破坏性 UID / 昵称实时隐藏（完美替代 `ApplepieManager` 与旧版着色器隐藏 Mod）**
   - 独立控制 **右下角 UID 水印**、**右下角 Ping 延迟**、**ESC 菜单 UID/昵称**、**个人与好友名片 UID/昵称**，保留原始字符串不破坏，打开菜单或名片时拨动开关下一帧即刻隐藏/恢复。

---

## 📦 安装与使用方法（两步即用）

> [!WARNING]
> 1. 请**卸载 / 删除** `EFMI\Mods` 文件夹下的旧版着色器类 **`Hide UI＆UID`** Mod（[GameBanana #657915](https://gamebanana.com/mods/657915)，高延迟漏 UID、抹除 Ping 显示且掉帧）。
> 2. 如果你的 `<游戏根目录>\plugin\` 下曾放过旧版 **`applepie_manager.dll`** 或独立测试版 **`EFMI-ForceLOD0.dll`**，请将其删除——所有功能已 100% 整合在本插件 `hide_uid.dll` 中！

**共存前提检查：**
1. 通过 **XXMI Launcher** 以 **DX11 模式 (`-force-d3d11`)** 启动游戏，同时游戏根目录保留 EFF 的 `d3dcompiler_47.dll`（若同时使用 EFF Mod 则保留 `plugin\eff.dll`；即使只玩 EFMI Mod 也可仅凭 `d3dcompiler_47.dll` 挂载本插件）。
2. **切勿对同一个角色同时启用 EFMI Mod 和 EFF Mod**（不同角色分别使用 EFMI 和 EFF 完全互不干扰）。

**安装步骤：**
1. 前往 **[Releases](https://github.com/BakaMai/EFF-EFMI-Compatibility-Plugin/releases)** 下载最新压缩包。
2. 将 `hide_uid.dll` 和 `hide_uid.ini` 放入 **`<游戏根目录>\plugin\`** 文件夹即可：

```text
Arknights Endfield/                 (包含 Endfield.exe 的游戏根目录)
├── d3dcompiler_47.dll              <-- EFF 代理加载器（自动扫描加载 plugin\*.dll）
└── plugin/
    ├── hide_uid.dll                <-- ✨ 本插件主程序（DX11共存修复 + UID隐藏 + LOD0锁定）
    ├── hide_uid.ini                <-- ✨ 本插件配置文件（HOME 面板修改后自动保存）
    ├── eff.dll                     <-- EFF 核心插件（可选）
    ├── eff.ini
    └── mods/                       <-- EFF 格式 Mod 存放目录
```

**游戏内操作：**
- 按 **`HOME`**（默认热键，可在面板底部一键录制改键）：呼出 / 收起 **`EFF · EFMI 兼容与增强面板`**（拖拽顶部标题栏可自由移动，按 `Esc` 收起）。
- 想开启远距满血高模时，点击面板顶部 **`高模 LOD0 锁定模式`** 右侧的 **`[ 角色 ]`**（推荐日常常驻）或 **`[ 全景 ]`**，同屏所有角色会在 **1 帧内立即切换并自动保存**！

---

## ⚙️ 配置文件说明 (`plugin/hide_uid.ini`)

所有选项均可在游戏内按 `HOME` 通过图形面板点击实时调整（自动保存），也可手动编辑 `plugin\hide_uid.ini`（从旧版升级时会自动保留原设置并补齐新配置项）：

| 分类 | 配置项 | 默认值 | 功能说明 |
| :--- | :--- | :---: | :--- |
| **面板 (`[gui]`)** | `toggle_key` | **`HOME`** | 游戏内呼出/收起控制面板热键（如 `HOME`、`END`、`F9`、`Ctrl+HOME`；填 `NONE` 禁用热键） |
| **面板 (`[gui]`)** | `language` | **`zh`** | 面板界面语言：`zh`（中文） / `en`（English） |
| **高模锁定 (`[lod]`)** | `lod_mode` | **`0`** | 远距 `LOD0` 锁定档位：`0` = **默认关闭**（原生 LOD），`1` = **仅角色/干员/NPC/武器锁 `LOD0`**（推荐），`2` = **角色 + 全场景山石草木建筑锁 `LOD0`** |
| **高模锁定 (`[lod]`)** | `keep_far_cloth_face` | **`1`** | 开启 `LOD0` 时，保持远处干员/NPC 裙摆发丝物理 (`BeyondCloth`) 与面部表情常驻（`1` = 开启，`0` = 仅锁网格骨骼） |
| **水印 (`[uid]`)** | `hide_uid` | **`1`** | **隐藏** 画面右下角常驻 UID 水印 |
| **水印 (`[uid]`)** | `hide_ping` | **`0`** | **保留显示** 右下角网络延迟 (Ping ms) |
| **菜单 (`[uid]`)** | `hide_menu_uid` | **`1`** | **隐藏** ESC 菜单界面 UID (`ManagerNumber`) |
| **菜单 (`[uid]`)** | `hide_menu_name` | **`0`** | **保留显示** ESC 菜单界面管理员昵称 (`ManagerName` / `WatchPanel`) |
| **名片 (`[uid]`)** | `hide_card_uid` | **`1`** | **隐藏** 个人名片 / 好友名片页 UID (`PlayerUidTxt`) |
| **名片 (`[uid]`)** | `hide_card_name` | **`1`** | **隐藏** 个人名片 / 好友名片页昵称 (`PersonalInfoNode`) |
| **共存修复 (`[eff]`)** | `fix_eff_panel` | **`1`** | **开启** EFF `Ins` 面板防崩溃隔离与 3DMigoto `res_width` / `res_height` 分辨率保护 |

---

## 🛠️ 从源码编译

仓库已内置完整的 `MinHook` C 源码，无任何外部第三方库依赖，支持 **Visual Studio (MSVC `cl.exe`)** 或 **[Zig](https://ziglang.org/) (`zig cc`)** 一键编译：

```bat
build.bat
```

编译产物输出至：`plugin\hide_uid.dll`

---

## 🙏 致谢与开源协议

- **[ssice-a/EFF](https://github.com/ssice-a/EFF)**：Endfield 资源级 Mod 框架与 `d3dcompiler_47.dll` 插件加载生态。
- **[zonemodAE/ApplepieManager](https://github.com/zonemodAE/ApplepieManager)**：三层 IL2CPP 文本节点隐藏思路参考（`il2cpp_text_scanner.h`）。
- **[bo3b/3Dmigoto](https://github.com/bo3b/3Dmigoto) & [SpectrumQT/EFMI](https://github.com/SpectrumQT/EFMI-Package)**：3DMigoto / XXMI / EFMI 渲染框架。
- **[TsudaKageyu/minhook](https://github.com/TsudaKageyu/minhook)**：轻量级 x86/x64 API Hook 库（BSD-2-Clause）。

本项目遵循 **[GNU Affero General Public License v3.0 (AGPL-3.0)](./LICENSE)** 开源协议。
