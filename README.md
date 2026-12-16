# WhitePin

<p align="left">
  <img src="resources/app_icon.png" alt="WhitePin Icon" width="96" />
</p>

**WhitePin** 是一款追求极致轻量与稳定性的跨平台桌面截图、标注、桌面贴图、滚动长截图、区域录屏、离线 OCR 与翻译工具（基于 C++20 与 Qt 6 Widgets 构建，无 `QtWebEngine`/`QtQml`/`QtNetwork` 等重型运行时膨胀）。

## 核心特性

- **智能截图与精致标注**：多屏物理像素零偏差采集（支持混合 DPI / Retina），支持 4×4 px 级控件元素吸附与滚轮层级切换；提供矩形、椭圆、箭头、画笔、荧光笔、马赛克/高斯模糊、渐变胶囊序号标注与文字输入，支持截图圆角设置。
- **桌面贴图**：一键将选区或剪贴板图文固定至桌面最顶层，支持滚轮缩放、透明度调节、旋转翻转、鼠标穿透、缩略图折叠与二次标注。
- **自适应滚动长截图**：支持网页/应用中间局部滚动分栏（自动锁定并仅对变化分栏做垂直像素拼接），支持自动向下滚动或手动滚屏，Esc / 按钮随时结束。
- **原生区域录屏**：支持硬件/系统原生 H.264 `.mp4`（Windows Media Foundation / macOS `AVAssetWriter`）与高保真 `.gif` 录制，可选含光标录制。
- **离线 OCR 与 16 家翻译引擎**：
  - 离线 OCR：Windows 调用系统 WinRT `Windows.Media.Ocr`（含小图自适应超分与深色反相增强）；macOS 调用 `Vision.framework` `VNRecognizeTextRequest` 高精度识别并支持中英日韩自动混排。
  - 翻译支持：**选区内原位覆盖翻译**（按 `Tab` 切换原文/译文）与**独立对照翻译弹窗**，内置免费 Google 翻译、Google Gemini、OpenAI、Claude、DeepSeek、阿里通义 Qwen-MT、智谱 GLM、硅基流动、DeepL、DeepLX、百度翻译及自定义 JSON 等 16 种配置。
- **更新中心**：支持检查 GitHub Releases 最新版本、弹窗展示「本次更新内容」、在线下载更新包，以及可双向同步的「自动检查更新」「不提示更新」与「忽略此版本」策略。

## macOS 系统权限说明

首次在 macOS（14.0+）启动 WhitePin 时，应用会自动弹出权限引导窗（也可随时在 **偏好设置 → 通用与截图 → macOS 系统权限** 查看状态）：

1. **屏幕录制权限（必需）**：用于截图采集、滚动长截图、区域录屏与 OCR；在「系统设置 → 隐私与安全性 → 屏幕录制」勾选 **WhitePin** 后，若系统提示请重新启动一次 WhitePin 即可生效。
2. **辅助功能权限（推荐）**：用于识别第三方应用内部控件边界（类似 Snipaste 精细吸附）以及向滚动窗口注入自动滚轮事件。

## 默认快捷键

| 功能 | Windows 默认 | macOS 默认 |
| --- | --- | --- |
| 开始智能截图 | `F1` | `Option + 1` |
| 剪贴板 / 选区贴图 | `F3` | `Option + 3` |
| 显示 / 隐藏全部贴图 | `Shift + F3` | `Option + Shift + 3` |
| 解除所有鼠标穿透 | `Ctrl + Alt + T` | `Option + Control + T` |
| 截图中离线 OCR / 翻译 | `O` / `T`（弹窗 `Shift+T`） | `O` / `T`（弹窗 `Shift+T`） |

> 所有全局快捷键均可在托盘图标右键 **偏好设置 → 通用与截图** 中自由修改或清空。

## 从源码构建

### Windows（Visual Studio 2022 + Qt 6.8 + Ninja）

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package
```

输出位于 `dist/WhitePin` 与 `dist/WhitePin-v1.1.0-win64-portable.zip`。

### macOS（macOS 14.0+，Xcode Command Line Tools + Qt 6）

```bash
chmod +x macos/build_macos.sh
./macos/build_macos.sh
```

输出位于 `dist/WhitePin.app` 与 `dist/WhitePin-v1.1.0-macos.dmg`。
