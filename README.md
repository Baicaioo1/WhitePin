<div align="center">

<img src="resources/app_icon.png" alt="WhitePin Logo" width="88" height="88" />

# WhitePin

**极致轻量的跨平台原生截图、标注、桌面贴图、滚动长截图与原位翻译工具**

**简体中文（当前）** | [English](docs/README.en.md)

<!-- AUTO:BADGES:START -->
<p>
  <a href="https://github.com/Baicaioo1/WhitePin/releases/tag/v1.3.7"><img src="https://img.shields.io/badge/release-v1.3.7-38BDF8?style=flat-square&labelColor=0F172A" alt="Release v1.3.7" /></a>
  <img src="https://img.shields.io/badge/platform-Windows%2010%2F11%20%7C%20macOS%2014%2B-64748B?style=flat-square&labelColor=0F172A" alt="Platform" />
  <img src="https://img.shields.io/badge/core-1.28%20MB-0A84FF?style=flat-square&labelColor=0F172A" alt="Core Size" />
  <img src="https://img.shields.io/badge/tests-31%2F31%20passed-22C55E?style=flat-square&labelColor=0F172A" alt="Tests" />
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
| **1.28 MB**<br><sub>Windows `WhitePin.exe` · C++20</sub> | **0 重型框架**<br><sub>无 Electron / WebEngine / Qml / Svg</sub> | **16 家接口**<br><sub>含免费 Google · Gemini · 原位译</sub> | **31 / 31 PASS**<br><sub>桌面与 offscreen 双模式门禁</sub> |
<!-- AUTO:KPI:END -->

---

<!-- AUTO:WHATS_NEW:START -->
### 最新更新 · `v1.3.7` （2026-12-25）

- **修复 Windows 远程桌面长截图消失并升级自动上下识别长截图**：将长截图与录屏边框移至选区外侧并规避远程桌面下 `WDA_EXCLUDEFROMCAPTURE` 隐身问题，补齐 GDI/Qt 抓图与虚拟桌面光标回退；升级自动快速回顶探测、动态自适应步长加速拼接与底部识别，并在 macOS 缓存 `SCContentFilter` 消除逐帧 XPC 卡顿。
- **大幅优化 macOS 首次截图速度与整体交互流畅度**：应用启动后台异步预热 `ScreenCaptureKit` 及截屏管线，移除双份 4K/5K 全屏蒙层拷贝并延后毛玻璃模糊，同时缓存显示器拓扑、收紧 AX 控件遍历预算，显著消除首启卡顿与拖拽掉帧。
- **修复 macOS 权限引导遗漏与排版溢出**：授权首个权限后重进应用继续引导剩余未授权项（录屏 / 辅助功能）；底部按钮重构为双行布局，彻底解决「重启应用使权限生效」被挤出窗外的问题。
- **重构 macOS 状态栏交互与分类菜单**：macOS 状态栏图标左右键点击均打开功能页；菜单采用灰色细线分组排版（截录 / 贴图剪贴板 / 设置与权限 / 版本更新 / 退出）并原生右对齐显示快捷键符号（`⌥1`、`⌘,` 等），同时新增一键「GIF 录制」入口。
- **设置页上沿自适应、工具条微缩与双端色板统一**：收窄设置页宽度并在切换分类/子页时锁定上沿 `y` 坐标自适应高度；截图工具条按钮回调至 `31px`（图标 `19px`）黄金比例；去除 Windows 偏蓝 DWM/输入框着色，双端统一为中性深灰石墨色板。
- **全应用矢量高清图标与无毛刺边框升级**：`icon_factory` 升级为实时 DPR 矢量 `QIconEngine` 并修复设置页/更新弹窗图标 1x 硬缩放模糊；`makeMacCard`、更新提示卡及悬浮边框全面升级为 `QPainter` 抗锯齿内缩绘制，消除残留圆角毛刺。
- **录屏界面功能全面增强**：录前新增分辨率/画质缩放档位（原画 / 1080p / 720p / 50%）、倒计时（无 / 3s / 5s）、点击高亮波纹与快捷保存目录切换；录中支持实时红笔画笔标注 + 清屏与一键截帧；录完直接展示快捷操作栏（播放预览 / 打开目录 / 复制路径）。

<details>
<summary>查看近期历史版本变更（来自 CHANGELOG.md）</summary>

#### v1.3.6 (2026-12-25)

- **定稿全新应用图标（方案 D · 单卡居中）**：基于 WhiteSee 家族统一的 `82.8%` 白色连续圆角底板，采用居中单层蓝山太阳风景卡片搭配右上角苹果珊瑚暖红立体图钉（`#DC2922 → #FF6854`，纯白分离描边 + 暖色柔投影，完全避开太阳且完整落在白底圆角内零裁切），同步更新双端 `app_icon_1024.png`、`app_icon.png`、`app_icon.ico` 与 `AppIcon.icns`，在 Dock 与 32px 状态栏均极具辨识度。

#### v1.3.5 (2026-12-25)

- **加大工具栏尺寸并隔离截图重选交互**：放大截图主工具栏（`35×35` 按钮 / `22px` 图标）、次级样式栏、贴图悬浮栏、OCR 栏与翻译栏尺寸；`GlassPanelWidget` 完整消费面板鼠标/滚轮事件并过滤翻译按钮右键按下，已选标注工具时点击选区外不再清空选区或重置工具栏，截图后再框选与工具栏互不干扰。
- **重绘应用图标并移除应用内 Slogan**：对照 WhiteSee 统一白底蓝标家族风格，将蓝山卡片居中放大并缩小图钉移至右下角（同步更新 `app_icon_1024.png`、`app_icon.png`、`app_icon.ico`）；删除托盘提示与偏好设置顶栏副标题 Slogan，仅展示应用名 `WhitePin`。
- **重构 macOS `.pkg` 专属缓存更新与系统安装器链路**：
  - 将 `.pkg` 下载至应用专属缓存目录 `~/Library/Caches/<BundleID>/Updates/`（不再触碰或扫描 `~/Downloads`，移除 `NSDownloadsFolderUsageDescription` 权限申请）。
  - 下载先写入 `.part` 临时文件，完成后校验文件大小、`xar!` 前 4 字节与 SHA-256（若远端提供），原子重命名为正式 `.pkg` 并写入 `cache_meta.json`；再次点击同版本若本地缓存通过完整校验则直接复用。
  - 校验通过后执行 `xattr -d com.apple.quarantine` 清隔离、写入 `UserDefaults` 待完成升级标记并直接调用系统原生 `/System/Library/CoreServices/Installer.app`；弹窗切入「安装包已就绪」态提供「打开安装器 (.pkg)」「在访达中显示」「删除安装包」「退出当前应用」四项操作（退出前先干净关闭所有模态弹窗与独立设置窗）。
- **新增双删除安装包入口与防打扰策略**：就绪页支持一键红色「删除安装包」即时清理 `.pkg`/`.part`/`cache_meta.json` 并提示释放空间；升级重启或手动检查“已是最新”时自动清理 `.part` 等杂项并保留 `<=` 当前版本的 `.pkg`，在更新弹窗顶部展示橙色删除提示卡片（「删除安装包」「在访达中显示」「暂保留」），点「暂保留」记入 `UserDefaults` 忽略名单直到下次升级新版本时自动重置。

#### v1.3.4 (2026-12-24)

- **彻底修复 macOS 应用内热更新退出后未替换成功**：
  - 根因：旧逻辑依赖 POSIX `access(W_OK)` 误判 `/Applications/WhitePin.app` 可直写，绕过管理员授权后在异步后台脚本中触发 macOS App Management（`EPERM`）拦截静默 `exit 1`，导致主程序退出但磁盘版本仍是旧版。
  - 修复：利用 macOS 运行中可执行文件可被原子 `rename()` 替换的特性，改为**退出前同步替换**——先执行真实写探针，若探针失败或直写失败自动弹出 `osascript` 管理员授权同步执行 `ditto` 同盘暂存 + 原子替换；在关闭旧进程前直接读取磁盘 `Contents/Info.plist` 强校验版本号，确认已更新至目标版本后才拉起轻量用户重启器并退出；若未通过校验则绝不关闭旧程序，平滑回退下载目录安装向导并写入 `~/Library/Application Support/WhitePin/last_update.log`。

完整记录见 [CHANGELOG.md](CHANGELOG.md)。
</details>
<!-- AUTO:WHATS_NEW:END -->

---

<a id="download"></a>

## 下载与安装

<!-- AUTO:DOWNLOADS:START -->
| 平台 | 推荐版本 | 体积 | 直接下载（自动同步至最新正式版） |
| :--- | :--- | :---: | :--- |
| **Windows 10/11 (x64)** | 安装向导版（推荐） | `9.61 MB` | [<img src="https://img.shields.io/badge/Setup-v1.3.7-2B7DA3?style=flat-square&labelColor=0F172A" height="22" alt="Windows Setup">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/WhitePin-v1.3.7-win64-Setup.exe) |
| **Windows 10/11 (x64)** | 免安装便携版 | `11.2 MB` | [<img src="https://img.shields.io/badge/Portable-v1.3.7-559EC4?style=flat-square&labelColor=0F172A" height="22" alt="Windows Portable">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/WhitePin-v1.3.7-win64-portable.zip) |
| **macOS 14+ (Apple / Intel)** | DMG 拖放版 | `30.2 MB` | [<img src="https://img.shields.io/badge/DMG-macOS%2014%2B-000000?style=flat-square&logo=apple&logoColor=white" height="22" alt="macOS DMG">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/WhitePin-v1.3.7-macos.dmg) |
| **macOS 14+ (Apple / Intel)** | PKG 安装包（热更新默认） | `26.7 MB` | [<img src="https://img.shields.io/badge/PKG-macOS%2014%2B-0A84FF?style=flat-square&logo=apple&logoColor=white" height="22" alt="macOS PKG">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/WhitePin-v1.3.7-macos.pkg) |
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
./macos/upload_release.sh v1.3.7
# 仅本地编译打包（不上传）：
./macos/build_macos.sh --install-deps --install
```
产物：`dist/WhitePin.app`、`dist/WhitePin-v1.3.7-macos.dmg`、`dist/WhitePin-v1.3.7-macos.pkg` 与 `dist/SHA256SUMS.txt`。

#### Windows（VS 2022 + Qt 6.8 + Ninja + 可选 Inno Setup 6）
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package
```
产物：`dist/WhitePin`、`dist/WhitePin-v1.3.7-win64-portable.zip`（本机有 Inno Setup 6 时同步产出 `WhitePin-v1.3.7-win64-Setup.exe`）。

#### 发版与 README 自动同步
```bash
git tag -a v1.3.7 -m "WhitePin v1.3.7"
git push origin v1.3.7
# 本地预览/校验同步结果：
python3 scripts/sync_readme.py --fetch-release
python3 scripts/sync_readme.py --check
```
<!-- AUTO:BUILD_CMD:END -->

> GitHub Actions 会在每次发布/编辑 Release、更新 `CHANGELOG.md` / `CMakeLists.txt` 以及 Mac mini 执行 `upload_release.sh` 上传 `.dmg`/`.pkg` 后，自动运行 [`sync-readme.yml`](.github/workflows/sync-readme.yml) 刷新本页版本号、KPI、最新更新内容、实时包体积与 Hero SVG。

</details>
