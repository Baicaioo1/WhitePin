<div align="center">

<img src="resources/app_icon.png" alt="WhitePin Logo" width="88" height="88" />

# WhitePin

**极致轻量的跨平台原生截图、标注、桌面贴图、滚动长截图与原位翻译工具**

**简体中文（当前）** | [English](docs/README.en.md)

<!-- AUTO:BADGES:START -->
<p>
  <a href="https://github.com/Baicaioo1/WhitePin/releases/tag/v1.3.4"><img src="https://img.shields.io/badge/release-v1.3.4-38BDF8?style=flat-square&labelColor=0F172A" alt="Release v1.3.4" /></a>
  <img src="https://img.shields.io/badge/platform-Windows%2010%2F11%20%7C%20macOS%2014%2B-64748B?style=flat-square&labelColor=0F172A" alt="Platform" />
  <img src="https://img.shields.io/badge/core-1.28%20MB-0A84FF?style=flat-square&labelColor=0F172A" alt="Core Size" />
  <img src="https://img.shields.io/badge/tests-29%2F29%20passed-22C55E?style=flat-square&labelColor=0F172A" alt="Tests" />
  <a href="https://github.com/Baicaioo1/WhitePin/actions"><img src="https://img.shields.io/github/actions/workflow/status/Baicaioo1/WhitePin/release.yml?branch=main&style=flat-square&label=CI&labelColor=0F172A" alt="CI Status" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-64748B?style=flat-square&labelColor=0F172A" alt="MIT License" /></a>
</p>
<!-- AUTO:BADGES:END -->

[立即下载](#download) · [实机界面](#visual-overview) · [热更新链路](#hot-update) · [工具对比](#comparison) · [快捷键](#shortcuts) · [原生架构](#architecture) · [更新日志](CHANGELOG.md)

<br />

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/hero-dark.svg" />
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/hero-light.svg" />
  <img src="docs/assets/hero-dark.svg" width="100%" alt="WhitePin 跨平台原生截图、原位覆盖翻译、桌面贴图与应用内热更新工作台" />
</picture>

</div>

<br />

> 拒绝动辄百 MB 的 Electron 壳和繁琐的手动更新。**WhitePin** 基于 C++20 与 Qt 6 Widgets 原生构建，在 **Windows** 与 **macOS 14+** 上直接调用系统底层捕获、离线 OCR 与硬编录屏能力，开箱即用，静默守护。

<!-- AUTO:KPI:START -->
| 核心体积 | 运行时依赖 | 翻译引擎 | 自动化测试 |
| :---: | :---: | :---: | :---: |
| **1.28 MB**<br><sub>Windows `WhitePin.exe` · C++20</sub> | **0 重型框架**<br><sub>无 Electron / WebEngine / Qml / Svg</sub> | **16 家接口**<br><sub>含免费 Google · Gemini · 原位译</sub> | **29 / 29 PASS**<br><sub>桌面与 offscreen 双模式门禁</sub> |
<!-- AUTO:KPI:END -->

---

<!-- AUTO:WHATS_NEW:START -->
### 最新更新 · `v1.3.4` （2026-12-24）

- **彻底修复 macOS 应用内热更新退出后未替换成功**：
  - 根因：旧逻辑依赖 POSIX `access(W_OK)` 误判 `/Applications/WhitePin.app` 可直写，绕过管理员授权后在异步后台脚本中触发 macOS App Management（`EPERM`）拦截静默 `exit 1`，导致主程序退出但磁盘版本仍是旧版。
  - 修复：利用 macOS 运行中可执行文件可被原子 `rename()` 替换的特性，改为**退出前同步替换**——先执行真实写探针，若探针失败或直写失败自动弹出 `osascript` 管理员授权同步执行 `ditto` 同盘暂存 + 原子替换；在关闭旧进程前直接读取磁盘 `Contents/Info.plist` 强校验版本号，确认已更新至目标版本后才拉起轻量用户重启器并退出；若未通过校验则绝不关闭旧程序，平滑回退下载目录安装向导并写入 `~/Library/Application Support/WhitePin/last_update.log`。

<details>
<summary>查看近期历史版本变更（来自 CHANGELOG.md）</summary>

#### v1.3.3 (2026-12-24)

- **修复 macOS 重置权限后系统设置页未自动出现 WhitePin**：`requestScreenRecordingPermission()` 在调用 `CGRequestScreenCaptureAccess()` 时同步触发 `ScreenCaptureKit`（`SCShareableContent`）强制 `tccd` 入表（适配 macOS 14+）；点击「重置旧授权记录」后延时 `250ms` 重新请求屏幕录制与辅助功能权限、`650ms` 打开设置页，并新增「定位应用」按钮一键在访达中选中 `WhitePin.app`。
- **大幅提升 macOS / Windows 截图启动与交互流畅度**：背景模糊优化为 `6× Fast` 下采样（4K/5K 启动耗时大幅下降）；`CaptureOverlay` 预渲染 `m_snapPixmap` 与 `m_dimmedPixmap` 缓存消除每帧全屏 `QImage` 上传与 `QPainterPath::subtracted()` 差集计算；缓存 `monitorOriginOffset()` 消除高频 `CGDisplayBounds` IPC 并去重 `HoverMove` / `MouseMove`；放大镜改用单次近邻贴图绘制；macOS `UiaElementCache` 增加 `10px / 45ms` 节流。
- **放大双端设置界面 UI 与字号**：偏好设置放大至 `960×720`（顶栏 `66px`、侧栏 `198px`、控件高 `34px`、行高 `52px`、正文 `14px`、页面标题 `19px`），更新弹窗（`540×560`）与权限引导（`560×450`）同步放大提升可读性；应用基础字号提升至 Windows `10pt` / macOS `13pt`。
- **彻底消除双端按钮边缘毛刺**：`theme.h` 新增分离式抗锯齿圆角原语 `paintSmoothRoundedRect()`（外留 `1.0px` 防裁切、填充与内缩 `1.0px` 描边彻底分离），新增全局 `SmoothControlStyle`（接管设置页、更新弹窗等全部 `QPushButton`），同步重构 `GlassToolButton`、`GlassActionButton`、`DotSizeButton`、`MacSwitch` 与 `LiquidSegmentedBar`，去除小数描边与角部水平高光叠线。

#### v1.3.2 (2026-12-24)

- **修复应用内热更新授权后卡死不退出（双端严重问题）**：`UpdateDialog::closeEvent` 在 `Mode::Installing` 态拦截了 `QApplication::quit()` 触发的 `closeAllWindows()`，导致旧进程永远停留在“已获得授权，正在自动替换安装并重启 WhitePin...”。现新增受控退出方法 `prepareForAppExit()`，保留用户误触拦截的同时允许程序更新/重启/退出直接放行，并统一改用 `QApplication::exit(0)` 可靠终止事件循环。
- **修复 macOS 更新后多出一个 WhitePin（双端严重问题）**：
  - `macos/build_macos.sh` 生成 `.pkg` 时强制设置 `BundleIsRelocatable = false`，杜绝 macOS 安装器将新应用重定位到额外目录。
  - `update_installer_mac.mm` 管理员热更新改用统一解包校验 + 原子替换当前 `.app`（不再调用 `installer -pkg`），使用 `nohup` 独立后台运行并记录日志至 `last_update.log`，先等待并清理残留 `WhitePin` 进程后再去掉 `open -n` 单实例拉起；`mac_window_style.mm` 权限重启同样去掉 `-n`。
  - `single_instance_mac.cpp` 将锁文件路径固定为 `/tmp/WhitePin_<UID>_*.lock`（不再依赖跨会话不一致的 `$TMPDIR`）并写入当前 PID。
- **加固 Windows 热更新退出兜底**：`update_installer_win.cpp` 的 Setup 与便携版替换脚本在等待旧进程 `12s` 后自动 `Stop-Process -Force` 清理残留旧进程再进行覆盖替换。

#### v1.3.1 (2026-12-24)

- **修复 macOS 点击截图桌面抖动**：在 `NSWindow` 显示前设为透明并锁定 `NSScreenSaverWindowLevel` 与精确 Cocoa 全屏帧，禁用系统窗口动画并在首帧绘制完毕后一次性原子显现；`CaptureOverlay` 直接读取 AppKit 真实窗口原点，彻底消除菜单栏钳位与异步 `moveEvent` 造成的跳动。
- **修复 macOS 截图选取后无法识别其它区域**：启用 `setAcceptsMouseMovedEvents:YES` 与 `Qt::WA_Hover` / `HoverMove` 兜底追踪并联动工具栏进入隐藏外选区高亮；修复 `mac_window_detector.mm` 误用 `kAXFocusedWindowAttribute` 裁剪后台窗口子元素的 Bug（改用 `CGWindowBounds` 并支持 `layer 0..19` 浮窗及系统级 hit-test 回退）；增强选区外悬停高亮对比度。
- **修复 macOS 图标未全部更新**：`build_macos.sh --install` 改将旧应用归档为 `.tar.gz` 并清理旧 `.app` 备份（消除 LaunchServices 索引旧图标污染），安装与热更新脚本均补充 `touch` + `lsregister -f -R` 及 Dock 刷新重启，并裁剪生成 macOS 菜单栏多倍率高清托盘图标。
- **解决 macOS 更新后权限开关仍在但仍提示未授权**：构建脚本自动创建并使用持久化本地签名证书 `WhitePin Local Signing`（稳定 Designated Requirement，后续更新不再改变 TCC 身份）；权限弹窗新增「重置旧授权记录」一键清除失效旧记录并重新请求授权。
- **双端截图工具栏升级真实毛玻璃与中性烟熏深灰审美**：剔除原有偏蓝渐变与高光光斑，新增极速双遍盒式高斯模糊后端，让工具栏、OCR 栏、翻译栏、尺寸角标与放大镜均实时透出模糊桌面内容，并将主/副工具栏圆角收紧至 `7px`。
- **全面消除按钮粗糙锯齿边缘**：新增纯 `QPainter` 抗锯齿矢量组件（`GlassToolButton`、`GlassActionButton`、`DotSizeButton`、`ColorSwatchButton`），替换工具栏、OCR 栏、译图栏、贴图悬浮条、录屏/滚屏浮窗与翻译弹窗上的 QSS 锯齿边框、字符圆点及方形色块，图标渲染精度由 `2×` 提升至 `3×` 并优化为苹果 `1.65px` 细润线宽。

完整记录见 [CHANGELOG.md](CHANGELOG.md)。
</details>
<!-- AUTO:WHATS_NEW:END -->

---

<a id="download"></a>

## 下载与安装

<!-- AUTO:DOWNLOADS:START -->
| 平台 | 推荐版本 | 体积 | 直接下载（自动同步至最新正式版） |
| :--- | :--- | :---: | :--- |
| **Windows 10/11 (x64)** | 安装向导版（推荐） | `9.58 MB` | [<img src="https://img.shields.io/badge/Setup-v1.3.4-2B7DA3?style=flat-square&labelColor=0F172A" height="22" alt="Windows Setup">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.4/WhitePin-v1.3.4-win64-Setup.exe) |
| **Windows 10/11 (x64)** | 免安装便携版 | `11.2 MB` | [<img src="https://img.shields.io/badge/Portable-v1.3.4-559EC4?style=flat-square&labelColor=0F172A" height="22" alt="Windows Portable">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.4/WhitePin-v1.3.4-win64-portable.zip) |
| **macOS 14+ (Apple / Intel)** | DMG 拖放版 | `30.1 MB` | [<img src="https://img.shields.io/badge/DMG-macOS%2014%2B-000000?style=flat-square&logo=apple&logoColor=white" height="22" alt="macOS DMG">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.4/WhitePin-v1.3.4-macos.dmg) |
| **macOS 14+ (Apple / Intel)** | PKG 安装包（热更新默认） | `26.7 MB` | [<img src="https://img.shields.io/badge/PKG-macOS%2014%2B-0A84FF?style=flat-square&logo=apple&logoColor=white" height="22" alt="macOS PKG">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.4/WhitePin-v1.3.4-macos.pkg) |
<!-- AUTO:DOWNLOADS:END -->

> [!TIP]
> **应用内热更新（无需再手动找安装包）**：从 `v1.2.0` 起，检测到新版本后只需点击弹窗中的 **「立即更新并重启」**，程序会在后台完成下载校验、原位替换旧版本并自动重启（自动保留 `whitepin.ini` 与所有翻译密钥）。

> [!NOTE]
> **首次启动系统安全提示（开源无商业签名构建）**
> - **Windows SmartScreen**：若弹出“Windows 已保护你的电脑”，点击 **更多信息 → 仍要运行** 即可。
> - **macOS Gatekeeper**：首次从下载包打开若提示无法验证开发者，按住 `Control` 右键 `WhitePin.app` 选择 **打开**，或在终端执行一次 `xattr -cr "/Applications/WhitePin.app"`。

---

<a id="visual-overview"></a>

## 实机界面与图文展示

### 1. 智能标注工具栏、渐变序号与选区原位翻译

悬浮工具栏采用 1Capture 风格半透明磨砂设计，二级参数栏按实际工具内容自适应收放；截图内按 `T` 即可在识别到的文字行上**原位覆盖翻译**（按 `Tab` 瞬切原文/译文对照）。

<p align="center">
  <img src="docs/assets/showcase-capture-translate.png" width="100%" alt="WhitePin 实机界面：悬浮标注工具栏、渐变胶囊序号与选区内原位覆盖翻译" />
</p>

### 2. macOS 风格偏好设置与 16 家翻译引擎

内置免费 Google 翻译（免密钥并自动继承系统代理）及 Gemini、OpenAI、Claude、DeepSeek、阿里通义 Qwen-MT、智谱 GLM、硅基流动、DeepL、百度翻译、自定义 JSON 等多引擎配置；全宽 Retina 展示各项高级模型参数。

<p align="center">
  <img src="docs/assets/showcase-settings.png" width="100%" alt="WhitePin 实机界面：macOS 风格偏好设置与 16 家翻译引擎高级参数" />
</p>

### 3. 应用内热更新中心与独立对照翻译弹窗

「自动检查更新」与「不提示更新」在设置页和更新弹窗间双向实时同步，发现新版本一键完成下载、替换并重启；截图内按 `Shift + T` 可呼出紧凑型独立对照翻译弹窗。

<p align="center">
  <img src="docs/assets/showcase-updater-popup.png" width="100%" alt="WhitePin 实机界面：应用内热更新中心与独立对照翻译弹窗" />
</p>

<a id="hot-update"></a>

### 4. 双端应用内热更新全链路

仅在确实无法自动替换时（例如只读/受保护目录、从 `.dmg` 镜像或 `AppTranslocation` 隔离路径直接运行、或用户取消管理员授权），才会自动将安装包转存至系统「下载」目录并拉起安装向导。

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/hotupdate-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/hotupdate-light.svg" />
    <img src="docs/assets/hotupdate-dark.svg" width="100%" alt="WhitePin 双端应用内热更新全链路流程图" />
  </picture>
</p>

---

<a id="comparison"></a>

## 同类工具对比

| 特性 | **WhitePin** | Snipaste | PixPin | CleanShot X |
| :--- | :---: | :---: | :---: | :---: |
| **原生平台支持** | **Windows + macOS 14+** | Win + macOS | Win + macOS | 仅 macOS |
| **核心理念** | **极致轻量 C++20 / Qt 6** | 轻量截图贴图 | 全功能工具箱 | 精致付费效率工具 |
| **4×4 px 精细元素吸附** | **支持（滚轮切层）** | 支持 | 支持 | 窗口级为主 |
| **分栏自适应滚动长截图** | **支持（自动/手动）** | — | 支持 | 支持 |
| **选区内原位覆盖翻译** | **支持（16 引擎 + Tab 对照）** | — | 弹窗翻译 | — |
| **原生 H.264 录屏 / GIF** | **支持（MF / AVAssetWriter）** | — | 支持 | 支持 |
| **应用内热更新** | **支持（双端自动替换重启）** | 内置更新 | 内置更新 | 内置更新 |
| **开源 / 免费** | **开源免费** | 免费（Pro 付费） | 免费（会员增值） | 付费 |

---

<a id="shortcuts"></a>

## 默认快捷键与系统权限

| 功能 | Windows 默认 | macOS 默认 |
| :--- | :---: | :---: |
| 开始智能截图 | `F1` | `Option + 1` |
| 剪贴板 / 选区贴图 | `F3` | `Option + 3` |
| 显示 / 隐藏全部贴图 | `Shift + F3` | `Option + Shift + 3` |
| 解除全部鼠标穿透 | `Ctrl + Alt + T` | `Option + Control + T` |
| 截图中离线 OCR | `O` | `O` |
| 截图中原位覆盖翻译 / 弹窗 | `T` / `Shift + T` | `T` / `Shift + T` |
| 贴图二次标注 / 缩放 / 透明 | `Space` / 滚轮 / `Ctrl + 滚轮` | `Space` / 滚轮 / `Ctrl/Cmd + 滚轮` |

> 所有全局快捷键均可在 **偏好设置 → 通用与截图** 中自由修改或清空。

<details>
<summary><strong>macOS 系统权限说明（屏幕录制 &amp; 辅助功能）</strong></summary>

首次在 macOS 14.0+ 启动时会自动弹出权限引导（也可在托盘 **偏好设置 → 通用与截图 → macOS 系统权限** 查看实时状态）：
1. **屏幕录制权限（必需）**：用于截图、滚动长截图、区域录屏与离线 OCR；开启后按提示重启一次生效。
2. **辅助功能权限（推荐）**：用于应用内 4×4 px 控件级吸附与滚动长截图自动滚轮注入。

完整说明见 [macos/使用说明.txt](macos/使用说明.txt)。

</details>

---

<a id="architecture"></a>

## 双端原生架构

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/architecture-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/architecture-light.svg" />
    <img src="docs/assets/architecture-dark.svg" width="100%" alt="WhitePin C++20 + Qt 6 Widgets 双端原生架构图" />
  </picture>
</p>

- **配置持久化与升级安全**：Windows 便携版优先读取同目录 `whitepin.ini`（安装版覆盖升级自动排除配置）；macOS 端固定保存在 `~/Library/Application Support/WhitePin/`（并自动迁移旧版包内配置），热更新替换 `.app` 零数据丢失。
- **极致精简的运行库体积**：构建与 CI 流水线强制校验 `Qt6Svg` / `Qt6Network` / `Qt6Qml` / `Qt6WebEngine` 等冗余库，确保安装包与常驻内存始终保持最小。

---

<details>
<summary><strong>开发者：本地构建、自动同步与发版工作流</strong></summary>

<!-- AUTO:BUILD_CMD:START -->
#### macOS（Mac mini 一键编译、测试、安装并上传）
```bash
./macos/upload_release.sh v1.3.4
# 仅本地编译打包（不上传）：
./macos/build_macos.sh --install-deps --install
```
产物：`dist/WhitePin.app`、`dist/WhitePin-v1.3.4-macos.dmg`、`dist/WhitePin-v1.3.4-macos.pkg` 与 `dist/SHA256SUMS.txt`。

#### Windows（VS 2022 + Qt 6.8 + Ninja + 可选 Inno Setup 6）
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package
```
产物：`dist/WhitePin`、`dist/WhitePin-v1.3.4-win64-portable.zip`（本机有 Inno Setup 6 时同步产出 `WhitePin-v1.3.4-win64-Setup.exe`）。

#### 发版与 README 自动同步
```bash
git tag -a v1.3.4 -m "WhitePin v1.3.4"
git push origin v1.3.4
# 本地预览/校验同步结果：
python3 scripts/sync_readme.py --fetch-release
python3 scripts/sync_readme.py --check
```
<!-- AUTO:BUILD_CMD:END -->

> GitHub Actions 会在每次发布/编辑 Release、更新 `CHANGELOG.md` / `CMakeLists.txt` 以及 Mac mini 执行 `upload_release.sh` 上传 `.dmg`/`.pkg` 后，自动运行 [`sync-readme.yml`](.github/workflows/sync-readme.yml) 刷新本页版本号、KPI、最新更新内容、实时包体积与 Hero SVG。

</details>
