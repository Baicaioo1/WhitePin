<div align="center">

<img src="resources/app_icon.png" alt="WhitePin" width="72" height="72" />

# WhitePin

轻盈的跨平台原生截图、标注、贴图与原位翻译工具

<!-- AUTO:BADGES:START -->
<p>
  <a href="https://github.com/Baicaioo1/WhitePin/releases/tag/v1.3.12"><img src="https://img.shields.io/badge/release-v1.3.12-0A84FF?style=flat-square&labelColor=18181B" alt="Release v1.3.12" /></a>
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
| **macOS** | [PKG](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.12/WhitePin-v1.3.12-macos.pkg) (`26.8 MB`) · [DMG](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.12/WhitePin-v1.3.12-macos.dmg) (`30.3 MB`) | macOS 14+ · Apple Silicon / Intel |
| **Windows** | [Setup](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.12/WhitePin-v1.3.12-win64-Setup.exe) (`9.69 MB`) · [Portable](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.12/WhitePin-v1.3.12-win64-portable.zip) (`11.4 MB`) | Windows 10/11 (x64) |

<sub>校验清单：[SHA256SUMS.txt](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.12/SHA256SUMS.txt) · 全部版本：[GitHub Releases](https://github.com/Baicaioo1/WhitePin/releases)</sub>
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
<summary><strong>最新更新 · v1.3.12（2026-12-29）</strong></summary>

- **大截图对照溢出智能提醒与一键切换**：新增 `canPlaceComparePanelOneToOne` 1:1 空间检测，当选区过大导致对照译图无法按原尺寸并排摆放时，弹出透明毛玻璃浮窗提供「仍要对照」（缩放继续展示，当前选区不再重复提醒）与「切换覆盖翻译」（直接复用 OCR 切入覆盖翻译）。
- **全局 UI 毛玻璃更通透**：拉低 `paintMacGlassPanel`（有模糊 `124–148` / 独立浮条 `174–194`）、顶部胶囊轨道、输入框、右键菜单与 Tooltip 不透明度并提亮内圈 1px 玻璃高光边；设置/更新/权限对话框同步叠加柔和通透度。
- **开机自启等设置跨更新持久化与自动重同步**：将 `general/autostart` 写入 `whitepin.ini` 持久化记忆；双端新增 `isAutostartPathCurrent()` 检测系统自启路径漂移，启动与更新后自动重建/刷新 macOS LaunchAgent（补齐 `launchctl enable`）与 Windows 注册表/计划任务自启项。
- **录屏全链路支持 120 帧**：设置页与录屏控制条新增 `120 FPS（极速高刷）` 选项，macOS `SCStream`/`AVAssetWriter` 与 Windows 采集线程/MediaFoundation 全链路放开至 `120 FPS`（码率上限提至 `60 Mbps`、帧间隔下限 `8ms`、队列扩容至 `24`，老旧 Windows GPU 自动回退帧率头保留原始时间戳）。
- **稳定性测试**：新增 `testCompareOverflowAutostart120FpsAndStability`，共 **41** 组离线测试套件连续 3 轮全量通过。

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
./macos/upload_release.sh v1.3.12
# 仅本地编译打包（不上传）：
./macos/build_macos.sh --install-deps --install
```
产物：`dist/WhitePin.app`、`dist/WhitePin-v1.3.12-macos.dmg`、`dist/WhitePin-v1.3.12-macos.pkg` 与 `dist/SHA256SUMS.txt`。

#### Windows（VS 2022 + Qt 6.8 + Ninja + 可选 Inno Setup 6）
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package
```
产物：`dist/WhitePin`、`dist/WhitePin-v1.3.12-win64-portable.zip`（本机有 Inno Setup 6 时同步产出 `WhitePin-v1.3.12-win64-Setup.exe`）。

#### 发版与 README 自动同步
```bash
git tag -a v1.3.12 -m "WhitePin v1.3.12"
git push origin v1.3.12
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
