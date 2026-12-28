<div align="center">

<img src="resources/app_icon.png" alt="WhitePin" width="72" height="72" />

# WhitePin

轻盈的跨平台原生截图、标注、贴图与原位翻译工具

<!-- AUTO:BADGES:START -->
<p>
  <a href="https://github.com/Baicaioo1/WhitePin/releases/tag/v1.3.10"><img src="https://img.shields.io/badge/release-v1.3.10-0A84FF?style=flat-square&labelColor=18181B" alt="Release v1.3.10" /></a>
  <img src="https://img.shields.io/badge/platform-macOS%2014%2B%20%7C%20Windows%2010%2F11-27272A?style=flat-square&labelColor=18181B" alt="Platform" />
  <a href="https://github.com/Baicaioo1/WhitePin/actions"><img src="https://img.shields.io/github/actions/workflow/status/Baicaioo1/WhitePin/release.yml?branch=main&style=flat-square&label=CI&labelColor=18181B" alt="CI Status" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-27272A?style=flat-square&labelColor=18181B" alt="MIT License" /></a>
</p>
<!-- AUTO:BADGES:END -->

[下载](#download) · [特性](#features) · [更新日志](CHANGELOG.md) · [English](docs/README.en.md)

<br />

<img src="docs/assets/preview.png" width="860" alt="WhitePin 截图与原位覆盖翻译" />

</div>

<a id="download"></a>

## 下载

<!-- AUTO:DOWNLOADS:START -->
| 平台 | 安装包 | 版本与要求 |
| :--- | :--- | :--- |
| **macOS** | [PKG](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.10/WhitePin-v1.3.10-macos.pkg) (`26.8 MB`) · [DMG](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.10/WhitePin-v1.3.10-macos.dmg) (`30.3 MB`) | macOS 14+ · Apple Silicon / Intel |
| **Windows** | [Setup](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.10/WhitePin-v1.3.10-win64-Setup.exe) (`9.65 MB`) · [Portable](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.10/WhitePin-v1.3.10-win64-portable.zip) (`11.3 MB`) | Windows 10/11 (x64) |

<sub>校验清单：[SHA256SUMS.txt](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.10/SHA256SUMS.txt) · 全部版本：[GitHub Releases](https://github.com/Baicaioo1/WhitePin/releases)</sub>
<!-- AUTO:DOWNLOADS:END -->

<a id="features"></a>

## 特性

- **原生极致轻量** — 基于 C++20 与 Qt 6 Widgets 构建，直接调用系统截屏与硬编能力，告别重型框架。
- **精细吸附与标注** — 支持 4×4 px 控件级吸附、滚轮切换层级与渐变胶囊序号标注。
- **选区原位翻译** — 内置 16 家引擎（含免密钥 Google 与 Gemini），截图内按 `T` 覆盖翻译、`Tab` 瞬切对照。
- **长截图与录屏** — 自动/手动滚动长截图拼接，以及原生 H.264 `.mov` / `.mp4` / `.gif` 区域与窗口录制。
- **桌面贴图与离线 OCR** — 一键置顶贴图、滚轮缩放调透，并直接调用系统离线文字识别。
- **应用内更新** — 校验校验和与签名，macOS 专属缓存拉起原生 `.pkg` 安装器，Windows 自动替换重启。

<!-- AUTO:WHATS_NEW:START -->
<details>
<summary><strong>最新更新 · v1.3.10（2026-12-28）</strong></summary>

- **新增「对照翻译 (`compare`)」显示方式与三模式全工具栏切换**：保留原始截图选区完整可见，在选区正上方浮空渲染同尺寸、同排版的译文面板（空间不足自动依次回退下方 / 右侧 / 左侧 / 等比缩放，并避免与翻译工具条及尺寸胶囊重叠）；支持将 `overlay`（原位覆盖）/ `compare`（对照翻译）/ `popup`（独立对照弹窗）任一设为默认，截图主工具栏（下拉箭头与右键菜单）、选区翻译工具条、OCR 工具栏与翻译弹窗均可切换另外两种方式，且 `overlay` ↔ `compare` 瞬时切换零重复 OCR/网络请求；`compare` 模式下复制/贴图/保存输出译图。
- **新增国内免费直连翻译接口（`youdao_free`）与双向自动降级**：接入有道移动翻译免密钥直连通道（实测国内无代理 ~160–200ms），支持多行换行保留、语种方向映射及防二次反转义的 HTML 实体解码；`google_free` 遇到 HTTP 429/403/5xx 或拦截页时优先降级至有道国内直连，再回退 MyMemory 分块通道；`youdao_free` 遇到不支持的语种对或临时异常时自动降级至 MyMemory，并在退出时立即中断等待。
- **截图翻译排版与全应用稳定性加固**：清除源码及测试中全部硬编码的 `"Microsoft YaHei UI"` / `"Segoe UI"` / `"Consolas"` 缺失字体引用，统一使用 `theme::uiFontFamily()` / `theme::monoFontFamily()`（QSS 将 `Menlo` 置于 `Consolas` 之前）；升级 `renderTranslatedOverlayImage` 按阅读顺序渲染、记录 `placedBoxes` 防重叠、移除多行 `+8px` 裁切隐患并支持向下安全扩框与灰阶背景高对比度前景色；修复 `updater.cpp` 中取消下载文案使用 `QLatin1String` 比较中文的 bug。
- **消除 macOS 首次截图加载卡顿**：将 `SCShareableContent` 缓存 TTL 由 30s 延长至 10min 并注册 `CGDisplayRegisterReconfigurationCallback` 在显示器拓扑变更时失效刷新，同步回退路径补齐 `shared_ptr` 超时守卫，预热排除自身进程且多屏截图并行化；`CaptureOverlay` 惰性创建 `CaptureToolbar` / `TextEditorOverlay` / `OcrActionBar` / `SelectionTranslateBar`，改用 `Qt::NoFormatConversion` 并把毛玻璃模糊移至后台线程；应用启动 120ms 后提前预热 ScreenCaptureKit、系统字体度量与常用图标。
- **回归测试**：新增 `testDomesticFreeAndCompareTranslate`（共 **38** 组离线 CTest 套件全部通过，零字体别名扫描停顿）。

完整记录见 [CHANGELOG.md](CHANGELOG.md)。
</details>
<!-- AUTO:WHATS_NEW:END -->

<details>
<summary><strong>快捷键</strong></summary>

| 功能 | macOS | Windows |
| :--- | :---: | :---: |
| 开始智能截图 | `⌥ 1` | `F1` |
| 剪贴板 / 选区贴图 | `⌥ 3` | `F3` |
| 显示 / 隐藏全部贴图 | `⌥ ⇧ 3` | `Shift + F3` |
| 解除全部鼠标穿透 | `⌥ ⌃ T` | `Ctrl + Alt + T` |
| 截图中离线 OCR | `O` | `O` |
| 原位翻译 / 对照弹窗 | `T` / `⇧ T` | `T` / `Shift + T` |
| 贴图二次标注 / 缩放 / 透明 | `Space` / 滚轮 / `⌘ 滚轮` | `Space` / 滚轮 / `Ctrl + 滚轮` |

</details>

<details>
<summary><strong>首次运行与权限说明</strong></summary>

- **macOS**：开源版未作 Apple 公证，首次打开若被拦截请右键选择「打开」，或执行 `xattr -cr "/Applications/WhitePin.app"`。在系统设置中开启 **屏幕录制**（必需）与 **辅助功能**（用于控件吸附与自动滚动）后重启生效。详见 [macos/使用说明.txt](macos/使用说明.txt)。
- **Windows**：若 SmartScreen 提示未知发布者，点击「更多信息 → 仍要运行」即可。

</details>

<details>
<summary><strong>架构与源码构建</strong></summary>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/architecture-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/architecture-light.svg" />
    <img src="docs/assets/architecture-dark.svg" width="840" alt="WhitePin 架构图" />
  </picture>
</p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/hotupdate-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/hotupdate-light.svg" />
    <img src="docs/assets/hotupdate-dark.svg" width="840" alt="WhitePin 更新链路图" />
  </picture>
</p>

<!-- AUTO:BUILD_CMD:START -->
#### macOS（Mac mini 一键编译、测试、安装并上传）
```bash
./macos/upload_release.sh v1.3.10
# 仅本地编译打包（不上传）：
./macos/build_macos.sh --install-deps --install
```
产物：`dist/WhitePin.app`、`dist/WhitePin-v1.3.10-macos.dmg`、`dist/WhitePin-v1.3.10-macos.pkg` 与 `dist/SHA256SUMS.txt`。

#### Windows（VS 2022 + Qt 6.8 + Ninja + 可选 Inno Setup 6）
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package
```
产物：`dist/WhitePin`、`dist/WhitePin-v1.3.10-win64-portable.zip`（本机有 Inno Setup 6 时同步产出 `WhitePin-v1.3.10-win64-Setup.exe`）。

#### 发版与 README 自动同步
```bash
git tag -a v1.3.10 -m "WhitePin v1.3.10"
git push origin v1.3.10
# 本地预览/校验同步结果：
python3 scripts/sync_readme.py --fetch-release
python3 scripts/sync_readme.py --check
```
<!-- AUTO:BUILD_CMD:END -->

</details>

<br />

<div align="center">

<sub>[WhitePin](https://github.com/Baicaioo1/WhitePin) · [WhiteSee](https://github.com/Baicaioo1/WhiteSee) · [WhiteDesk](https://github.com/Baicaioo1/WhiteDesk) · [WhitePaste](https://github.com/Baicaioo1/WhitePaste)</sub><br />
<sub>MIT License © 2026 Baicaioo1</sub>

</div>
