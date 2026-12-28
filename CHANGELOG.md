# WhitePin 更新日志

## v1.3.14 (2026-12-29)

- **macOS 升级原生 `SMAppService` 登录项与开机自启实时生效**：正式链接 `ServiceManagement.framework`，在 `.app` 包内优先调用 Apple 原生 `SMAppService` 注册/注销系统「登录项 → 登录时打开」（自动清理旧 LaunchAgent plist 防止重复拉起，更新重装后自动记忆并同步）；设置页拨动「开机自动启动」开关立即落盘生效，不再因直接关闭窗口丢失改动。
- **毛玻璃底色全面压深至近纯黑墨色**：macOS 改用 `NSVisualEffectMaterialUnderWindowBackground` 搭配近纯黑通透暗膜（`rgba(6,6,9,164) -> rgba(4,4,7,182)`），顶栏/侧栏/卡片/工具条同步去除发灰白雾；Windows 放通 DWM 标题栏亚克力并用 `CompositionMode_Clear` 消费顶层 QDialog 填充防止覆盖透明 Alpha，Win10 Acrylic 回退色同步压深为近黑 `0xCC090707`。
- **Windows 高权限自启路径精确校验**：`isAutostartPathCurrent()` 通过隐藏管道读取计划任务 XML 校验 `.exe` 路径，移动目录或重装自动更新路径，原地升级不再反复弹 UAC。

## v1.3.13 (2026-12-29)

- **设置页与主弹窗升级真正的实时窗后毛玻璃模糊**：
  - **macOS**：将原生 `NSVisualEffectView`（`Popover` 强毛玻璃材质 + `BehindWindow` 实时模糊）设为 `NSWindow` 根视图包裹 Qt 渲染层，叠加极轻通透暗膜（`rgba(18,18,24,28)`）与原生深色毛玻璃标题栏，窗后内容呈现明显柔和毛玻璃模糊，同时文字、开关与图标保持 100% 锐利不发虚。
  - **Windows**：移除纯降透明度方案，改为真正的系统级 GPU Acrylic 亚克力毛玻璃（Win11 `DwmExtendFrameIntoClientArea(-1)` + `DWMSBT_TRANSIENTWINDOW`；Win10 自动回退 `SetWindowCompositionAttribute` `ACCENT_ENABLE_ACRYLICBLURBEHIND`）。

## v1.3.12 (2026-12-29)

- **大截图对照溢出智能提醒与一键切换**：新增 `canPlaceComparePanelOneToOne` 1:1 空间检测，当选区过大导致对照译图无法按原尺寸并排摆放时，弹出透明毛玻璃浮窗提供「仍要对照」（缩放继续展示，当前选区不再重复提醒）与「切换覆盖翻译」（直接复用 OCR 切入覆盖翻译）。
- **全局 UI 毛玻璃更通透**：拉低 `paintMacGlassPanel`（有模糊 `124–148` / 独立浮条 `174–194`）、顶部胶囊轨道、输入框、右键菜单与 Tooltip 不透明度并提亮内圈 1px 玻璃高光边；设置/更新/权限对话框同步叠加柔和通透度。
- **开机自启等设置跨更新持久化与自动重同步**：将 `general/autostart` 写入 `whitepin.ini` 持久化记忆；双端新增 `isAutostartPathCurrent()` 检测系统自启路径漂移，启动与更新后自动重建/刷新 macOS LaunchAgent（补齐 `launchctl enable`）与 Windows 注册表/计划任务自启项。
- **录屏全链路支持 120 帧**：设置页与录屏控制条新增 `120 FPS（极速高刷）` 选项，macOS `SCStream`/`AVAssetWriter` 与 Windows 采集线程/MediaFoundation 全链路放开至 `120 FPS`（码率上限提至 `60 Mbps`、帧间隔下限 `8ms`、队列扩容至 `24`，老旧 Windows GPU 自动回退帧率头保留原始时间戳）。
- **稳定性测试**：新增 `testCompareOverflowAutostart120FpsAndStability`，共 **41** 组离线测试套件连续 3 轮全量通过。

## v1.3.11 (2026-12-28)

- **截图翻译 1:1 段落排版还原与长文智能分块防漏译**：macOS Vision OCR 放开小字号阈值（`minimumTextHeight = 0.0f`）并增加非反相优先识别；`youdao_free` / `google_free` / `MyMemory` 支持 `<= 400` 字符智能分块与按行二分自愈，消除长文截断与漏译；升级段落级 `TranslationBlock` 聚类、全局字号层级统一、前景色采样、无边框背景擦除（纯色/纵向渐变）及 `QTextLayout` 均匀渲染，并保留无需翻译的原始文本。
- **右键菜单栏排版重塑**：将顶部核心截图与录屏共 7 项合并为统一无分隔线区块（`开始截图`、`翻译截图`、`滚动长截图`、`区域录屏`、`App 窗口录屏`、`全屏录屏`、`GIF 录制`），全部配备 macOS 原生自适应单色模板图标（新增 `Crop`、`VideoCam`、`GIF` 矢量图标）；下方贴图与设置区保持纯文字对齐，低频操作收纳至 `更多贴图操作 >`，版本与检查更新合并为单行。
- **滚动长截图防黑屏与可靠性升级**：修复首帧未锁定拼接时预览透明导致的黑屏问题；macOS 补齐 `cfg.scalesToFit = YES`、`CGRectIntegral` 源框对齐与 `8×8` 全黑/透明帧自动回退全屏 CPU 裁剪，指针定位改用 `CGWarpMouseCursorPosition` 并新增像素平滑滚动（连续重复自动切换兼容行滚轮）；Windows 补齐 `BitBlt` 黑帧回退；拼接器升级 3 锚点向下最大可达范围匹配，精确全重叠 `rectMad` 优先，遇悬浮按钮/光标/气泡遮挡时自动回退截尾 80% 最优行 `trimmedRectMad`，并强化暗色低对比度识别。
- **新增「滚动长截图」设置页**：在「设置 → 录屏与保存 → 滚动长截图」提供默认滚动方式（自动/手动）、滚动速度（慢/中/快）、最大拼接高度（`12000`–`60000 px`）、自动裁剪静态侧边栏、自动滚动前先回到顶部（默认关闭，防止聊天/无限流误触下拉刷新）与触底自动停止共 6 项持久化设置。
- **App 窗口录屏改版为系统窗口列表选择器**：托盘点击 `App 窗口录屏` 或录屏浮层切换 `App 窗口` 标签时直接弹出毛玻璃窗口选择器，双端枚举包含被遮挡与最小化在内的已开启常规应用窗口（含应用图标、名称、标题、尺寸与后台徽标），支持实时搜索与刷新；选中后自动取消最小化、唤出前置，并在 240ms 动画结束后重查实时边界启动录制；同步修正托盘 `区域录屏`/`GIF 录制` 被默认模式覆盖的问题。
- **回归测试**：新增 `testBlockLayoutAndChunkedTranslation` 与 `testScrollReliabilitySettingsAndAppPicker`（共 **40** 组离线 CTest 套件全部通过）。

## v1.3.10 (2026-12-28)

- **新增「对照翻译 (`compare`)」显示方式与三模式全工具栏切换**：保留原始截图选区完整可见，在选区正上方浮空渲染同尺寸、同排版的译文面板（空间不足自动依次回退下方 / 右侧 / 左侧 / 等比缩放，并避免与翻译工具条及尺寸胶囊重叠）；支持将 `overlay`（原位覆盖）/ `compare`（对照翻译）/ `popup`（独立对照弹窗）任一设为默认，截图主工具栏（下拉箭头与右键菜单）、选区翻译工具条、OCR 工具栏与翻译弹窗均可切换另外两种方式，且 `overlay` ↔ `compare` 瞬时切换零重复 OCR/网络请求；`compare` 模式下复制/贴图/保存输出译图。
- **新增国内免费直连翻译接口（`youdao_free`）与双向自动降级**：接入有道移动翻译免密钥直连通道（实测国内无代理 ~160–200ms），支持多行换行保留、语种方向映射及防二次反转义的 HTML 实体解码；`google_free` 遇到 HTTP 429/403/5xx 或拦截页时优先降级至有道国内直连，再回退 MyMemory 分块通道；`youdao_free` 遇到不支持的语种对或临时异常时自动降级至 MyMemory，并在退出时立即中断等待。
- **截图翻译排版与全应用稳定性加固**：清除源码及测试中全部硬编码的 `"Microsoft YaHei UI"` / `"Segoe UI"` / `"Consolas"` 缺失字体引用，统一使用 `theme::uiFontFamily()` / `theme::monoFontFamily()`（QSS 将 `Menlo` 置于 `Consolas` 之前）；升级 `renderTranslatedOverlayImage` 按阅读顺序渲染、记录 `placedBoxes` 防重叠、移除多行 `+8px` 裁切隐患并支持向下安全扩框与灰阶背景高对比度前景色；修复 `updater.cpp` 中取消下载文案使用 `QLatin1String` 比较中文的 bug。
- **消除 macOS 首次截图加载卡顿**：将 `SCShareableContent` 缓存 TTL 由 30s 延长至 10min 并注册 `CGDisplayRegisterReconfigurationCallback` 在显示器拓扑变更时失效刷新，同步回退路径补齐 `shared_ptr` 超时守卫，预热排除自身进程且多屏截图并行化；`CaptureOverlay` 惰性创建 `CaptureToolbar` / `TextEditorOverlay` / `OcrActionBar` / `SelectionTranslateBar`，改用 `Qt::NoFormatConversion` 并把毛玻璃模糊移至后台线程；应用启动 120ms 后提前预热 ScreenCaptureKit、系统字体度量与常用图标。
- **回归测试**：新增 `testDomesticFreeAndCompareTranslate`（共 **38** 组离线 CTest 套件全部通过，零字体别名扫描停顿）。

## v1.3.9 (2026-12-28)

- **修复 Google 免费翻译 HTTP 429 HTML 报错并接入自动降级**：`google_free`（默认 `translate.googleapis.com`）在共享代理出口 IP 触发 `HTTP 429` / `403` / `5xx`、网络异常或非 JSON 网页时，自动按 `<= 420` UTF-8 字节分块降级到 MyMemory 公开 JSON 接口（严格拦截 `quotaFinished` 与 `MYMEMORY WARNING`，不影响自建镜像或私有/付费 API）；同时将非 JSON 原始 `<!DOCTYPE html>` 报错替换为清晰的中文限流与节点/API 切换提示。
- **新增「翻译截图」功能与独立全局快捷键**：新增 `CaptureIntent::Translate` / `CaptureOverlay::Intent::Translate`，框选松手后立即按当前 `translateDisplayMode`（覆盖译文 / 对照弹窗）触发翻译；配备独立全局快捷键 `hotkeyTranslateCapture`（macOS 默认 `Alt+2`，Windows 默认 `Alt+F1`），同步接入托盘菜单与「设置 → 快捷键」。
- **回归测试**：新增 `testTranslateFallbackAndTranslateCapture`（共 **37** 组离线 CTest 套件全部通过）。

## v1.3.8 (2026-12-27)

- **安全与配置加固**：`custom_json` 翻译模板改为单遍 `{{...}}` 占位符扫描，防止用户输入注入 `{{key}}` 泄露 API Key；配置文件落盘自动收紧为 `0600` 权限，并在读取损坏/越界 INI 时钳位修复。
- **macOS 抓屏、网络取消与多屏稳定性**：`frame_capturer_mac` 停机增加 `dispatch_sync` 排空队列，`mac_http` 改用显式串行队列与 200ms 取消轮询；截图与滚轮回调改用互斥 `shared_ptr` 状态与 `timedOut` 守卫，`mac_coords.h` 支持纯 C++ 引用并补齐混合 DPI 最近屏幕回退。
- **长截图、批注缓存与录屏可靠性**：`ScrollStitcher` 首帧拒绝 `< 32×48` 图像、锁定粘性页脚并重写 `previewImage` 为 O(1) 缩放切片；连续 5 帧空帧自动停止滚动采集；批注马赛克/模糊新增 64 项有界缓存，`pin_window` 草稿绘制消除全模型拷贝，`mp4_encoder_mac` 强制单调时间戳。
- **测试与构建流水线**：补齐 5 组极端边界套件（共 36 组离线 CTest），`build_macos.sh` 新增 `--dev` 增量构建、`--clean` 与 BSD 兼容的 3 份备份保留，发布脚本新增 `--no-install`。

## v1.3.7 (2026-12-25)

- **修复 Windows 远程桌面长截图消失并升级自动上下识别长截图**：将长截图与录屏边框移至选区外侧并规避远程桌面下 `WDA_EXCLUDEFROMCAPTURE` 隐身问题，补齐 GDI/Qt 抓图与虚拟桌面光标回退；升级自动快速回顶探测、动态自适应步长加速拼接与底部识别，并在 macOS 缓存 `SCContentFilter` 消除逐帧 XPC 卡顿。
- **大幅优化 macOS 首次截图速度与整体交互流畅度**：应用启动后台异步预热 `ScreenCaptureKit` 及截屏管线，移除双份 4K/5K 全屏蒙层拷贝并延后毛玻璃模糊，同时缓存显示器拓扑、收紧 AX 控件遍历预算，显著消除首启卡顿与拖拽掉帧。
- **修复 macOS 权限引导遗漏与排版溢出**：授权首个权限后重进应用继续引导剩余未授权项（录屏 / 辅助功能）；底部按钮重构为双行布局，彻底解决「重启应用使权限生效」被挤出窗外的问题。
- **重构 macOS 状态栏交互与分类菜单**：macOS 状态栏图标左右键点击均打开功能页；菜单采用灰色细线分组排版（截录 / 贴图剪贴板 / 设置与权限 / 版本更新 / 退出）并原生右对齐显示快捷键符号（`⌥1`、`⌘,` 等），同时新增一键「GIF 录制」入口。
- **设置页上沿自适应、工具条微缩与双端色板统一**：收窄设置页宽度并在切换分类/子页时锁定上沿 `y` 坐标自适应高度；截图工具条按钮回调至 `31px`（图标 `19px`）黄金比例；去除 Windows 偏蓝 DWM/输入框着色，双端统一为中性深灰石墨色板。
- **全应用矢量高清图标与无毛刺边框升级**：`icon_factory` 升级为实时 DPR 矢量 `QIconEngine` 并修复设置页/更新弹窗图标 1x 硬缩放模糊；`makeMacCard`、更新提示卡及悬浮边框全面升级为 `QPainter` 抗锯齿内缩绘制，消除残留圆角毛刺。
- **录屏界面功能全面增强**：录前新增分辨率/画质缩放档位（原画 / 1080p / 720p / 50%）、倒计时（无 / 3s / 5s）、点击高亮波纹与快捷保存目录切换；录中支持实时红笔画笔标注 + 清屏与一键截帧；录完直接展示快捷操作栏（播放预览 / 打开目录 / 复制路径）。

## v1.3.6 (2026-12-25)

- **定稿全新应用图标（方案 D · 单卡居中）**：基于 WhiteSee 家族统一的 `82.8%` 白色连续圆角底板，采用居中单层蓝山太阳风景卡片搭配右上角苹果珊瑚暖红立体图钉（`#DC2922 → #FF6854`，纯白分离描边 + 暖色柔投影，完全避开太阳且完整落在白底圆角内零裁切），同步更新双端 `app_icon_1024.png`、`app_icon.png`、`app_icon.ico` 与 `AppIcon.icns`，在 Dock 与 32px 状态栏均极具辨识度。

## v1.3.5 (2026-12-25)

- **加大工具栏尺寸并隔离截图重选交互**：放大截图主工具栏（`35×35` 按钮 / `22px` 图标）、次级样式栏、贴图悬浮栏、OCR 栏与翻译栏尺寸；`GlassPanelWidget` 完整消费面板鼠标/滚轮事件并过滤翻译按钮右键按下，已选标注工具时点击选区外不再清空选区或重置工具栏，截图后再框选与工具栏互不干扰。
- **重绘应用图标并移除应用内 Slogan**：对照 WhiteSee 统一白底蓝标家族风格，将蓝山卡片居中放大并缩小图钉移至右下角（同步更新 `app_icon_1024.png`、`app_icon.png`、`app_icon.ico`）；删除托盘提示与偏好设置顶栏副标题 Slogan，仅展示应用名 `WhitePin`。
- **重构 macOS `.pkg` 专属缓存更新与系统安装器链路**：
  - 将 `.pkg` 下载至应用专属缓存目录 `~/Library/Caches/<BundleID>/Updates/`（不再触碰或扫描 `~/Downloads`，移除 `NSDownloadsFolderUsageDescription` 权限申请）。
  - 下载先写入 `.part` 临时文件，完成后校验文件大小、`xar!` 前 4 字节与 SHA-256（若远端提供），原子重命名为正式 `.pkg` 并写入 `cache_meta.json`；再次点击同版本若本地缓存通过完整校验则直接复用。
  - 校验通过后执行 `xattr -d com.apple.quarantine` 清隔离、写入 `UserDefaults` 待完成升级标记并直接调用系统原生 `/System/Library/CoreServices/Installer.app`；弹窗切入「安装包已就绪」态提供「打开安装器 (.pkg)」「在访达中显示」「删除安装包」「退出当前应用」四项操作（退出前先干净关闭所有模态弹窗与独立设置窗）。
- **新增双删除安装包入口与防打扰策略**：就绪页支持一键红色「删除安装包」即时清理 `.pkg`/`.part`/`cache_meta.json` 并提示释放空间；升级重启或手动检查“已是最新”时自动清理 `.part` 等杂项并保留 `<=` 当前版本的 `.pkg`，在更新弹窗顶部展示橙色删除提示卡片（「删除安装包」「在访达中显示」「暂保留」），点「暂保留」记入 `UserDefaults` 忽略名单直到下次升级新版本时自动重置。

## v1.3.4 (2026-12-24)

- **彻底修复 macOS 应用内热更新退出后未替换成功**：
  - 根因：旧逻辑依赖 POSIX `access(W_OK)` 误判 `/Applications/WhitePin.app` 可直写，绕过管理员授权后在异步后台脚本中触发 macOS App Management（`EPERM`）拦截静默 `exit 1`，导致主程序退出但磁盘版本仍是旧版。
  - 修复：利用 macOS 运行中可执行文件可被原子 `rename()` 替换的特性，改为**退出前同步替换**——先执行真实写探针，若探针失败或直写失败自动弹出 `osascript` 管理员授权同步执行 `ditto` 同盘暂存 + 原子替换；在关闭旧进程前直接读取磁盘 `Contents/Info.plist` 强校验版本号，确认已更新至目标版本后才拉起轻量用户重启器并退出；若未通过校验则绝不关闭旧程序，平滑回退下载目录安装向导并写入 `~/Library/Application Support/WhitePin/last_update.log`。

## v1.3.3 (2026-12-24)

- **修复 macOS 重置权限后系统设置页未自动出现 WhitePin**：`requestScreenRecordingPermission()` 在调用 `CGRequestScreenCaptureAccess()` 时同步触发 `ScreenCaptureKit`（`SCShareableContent`）强制 `tccd` 入表（适配 macOS 14+）；点击「重置旧授权记录」后延时 `250ms` 重新请求屏幕录制与辅助功能权限、`650ms` 打开设置页，并新增「定位应用」按钮一键在访达中选中 `WhitePin.app`。
- **大幅提升 macOS / Windows 截图启动与交互流畅度**：背景模糊优化为 `6× Fast` 下采样（4K/5K 启动耗时大幅下降）；`CaptureOverlay` 预渲染 `m_snapPixmap` 与 `m_dimmedPixmap` 缓存消除每帧全屏 `QImage` 上传与 `QPainterPath::subtracted()` 差集计算；缓存 `monitorOriginOffset()` 消除高频 `CGDisplayBounds` IPC 并去重 `HoverMove` / `MouseMove`；放大镜改用单次近邻贴图绘制；macOS `UiaElementCache` 增加 `10px / 45ms` 节流。
- **放大双端设置界面 UI 与字号**：偏好设置放大至 `960×720`（顶栏 `66px`、侧栏 `198px`、控件高 `34px`、行高 `52px`、正文 `14px`、页面标题 `19px`），更新弹窗（`540×560`）与权限引导（`560×450`）同步放大提升可读性；应用基础字号提升至 Windows `10pt` / macOS `13pt`。
- **彻底消除双端按钮边缘毛刺**：`theme.h` 新增分离式抗锯齿圆角原语 `paintSmoothRoundedRect()`（外留 `1.0px` 防裁切、填充与内缩 `1.0px` 描边彻底分离），新增全局 `SmoothControlStyle`（接管设置页、更新弹窗等全部 `QPushButton`），同步重构 `GlassToolButton`、`GlassActionButton`、`DotSizeButton`、`MacSwitch` 与 `LiquidSegmentedBar`，去除小数描边与角部水平高光叠线。

## v1.3.2 (2026-12-24)

- **修复应用内热更新授权后卡死不退出（双端严重问题）**：`UpdateDialog::closeEvent` 在 `Mode::Installing` 态拦截了 `QApplication::quit()` 触发的 `closeAllWindows()`，导致旧进程永远停留在“已获得授权，正在自动替换安装并重启 WhitePin...”。现新增受控退出方法 `prepareForAppExit()`，保留用户误触拦截的同时允许程序更新/重启/退出直接放行，并统一改用 `QApplication::exit(0)` 可靠终止事件循环。
- **修复 macOS 更新后多出一个 WhitePin（双端严重问题）**：
  - `macos/build_macos.sh` 生成 `.pkg` 时强制设置 `BundleIsRelocatable = false`，杜绝 macOS 安装器将新应用重定位到额外目录。
  - `update_installer_mac.mm` 管理员热更新改用统一解包校验 + 原子替换当前 `.app`（不再调用 `installer -pkg`），使用 `nohup` 独立后台运行并记录日志至 `last_update.log`，先等待并清理残留 `WhitePin` 进程后再去掉 `open -n` 单实例拉起；`mac_window_style.mm` 权限重启同样去掉 `-n`。
  - `single_instance_mac.cpp` 将锁文件路径固定为 `/tmp/WhitePin_<UID>_*.lock`（不再依赖跨会话不一致的 `$TMPDIR`）并写入当前 PID。
- **加固 Windows 热更新退出兜底**：`update_installer_win.cpp` 的 Setup 与便携版替换脚本在等待旧进程 `12s` 后自动 `Stop-Process -Force` 清理残留旧进程再进行覆盖替换。

## v1.3.1 (2026-12-24)

- **修复 macOS 点击截图桌面抖动**：在 `NSWindow` 显示前设为透明并锁定 `NSScreenSaverWindowLevel` 与精确 Cocoa 全屏帧，禁用系统窗口动画并在首帧绘制完毕后一次性原子显现；`CaptureOverlay` 直接读取 AppKit 真实窗口原点，彻底消除菜单栏钳位与异步 `moveEvent` 造成的跳动。
- **修复 macOS 截图选取后无法识别其它区域**：启用 `setAcceptsMouseMovedEvents:YES` 与 `Qt::WA_Hover` / `HoverMove` 兜底追踪并联动工具栏进入隐藏外选区高亮；修复 `mac_window_detector.mm` 误用 `kAXFocusedWindowAttribute` 裁剪后台窗口子元素的 Bug（改用 `CGWindowBounds` 并支持 `layer 0..19` 浮窗及系统级 hit-test 回退）；增强选区外悬停高亮对比度。
- **修复 macOS 图标未全部更新**：`build_macos.sh --install` 改将旧应用归档为 `.tar.gz` 并清理旧 `.app` 备份（消除 LaunchServices 索引旧图标污染），安装与热更新脚本均补充 `touch` + `lsregister -f -R` 及 Dock 刷新重启，并裁剪生成 macOS 菜单栏多倍率高清托盘图标。
- **解决 macOS 更新后权限开关仍在但仍提示未授权**：构建脚本自动创建并使用持久化本地签名证书 `WhitePin Local Signing`（稳定 Designated Requirement，后续更新不再改变 TCC 身份）；权限弹窗新增「重置旧授权记录」一键清除失效旧记录并重新请求授权。
- **双端截图工具栏升级真实毛玻璃与中性烟熏深灰审美**：剔除原有偏蓝渐变与高光光斑，新增极速双遍盒式高斯模糊后端，让工具栏、OCR 栏、翻译栏、尺寸角标与放大镜均实时透出模糊桌面内容，并将主/副工具栏圆角收紧至 `7px`。
- **全面消除按钮粗糙锯齿边缘**：新增纯 `QPainter` 抗锯齿矢量组件（`GlassToolButton`、`GlassActionButton`、`DotSizeButton`、`ColorSwatchButton`），替换工具栏、OCR 栏、译图栏、贴图悬浮条、录屏/滚屏浮窗与翻译弹窗上的 QSS 锯齿边框、字符圆点及方形色块，图标渲染精度由 `2×` 提升至 `3×` 并优化为苹果 `1.65px` 细润线宽。

## v1.3.0 (2026-12-24)

- **选区外智能重选**：完成截图框选后，移动鼠标至选区外仍实时识别窗口与控件并显示液态玻璃虚线高亮，支持 `Tab` / 滚轮切换层级、单击直接切换新目标、拖拽重新绘制选区。
- **白底蓝标统一图标（对齐 WhiteSee 家族）**：重绘为与 `WhiteSee` 像素级一致的 `82.8%`（`212×212 @ 256`）白色连续圆角底板与底偏微阴影，搭配蓝渐变风景卡片（太阳 + 双峰）与高对比蓝色锚定图钉，双端 `.icns` 与 `.ico` 完全统一规范。
- **双层设置栏重构与 Apple 液态玻璃 UI**：偏好设置升级为「顶部大类胶囊切换栏 + 下方左侧小类导航」双层架构，全局卡片、按钮、下拉菜单、开关（含弹性按压动画）、分段栏（含滑动玻璃胶囊）、悬浮工具栏与弹窗全面升级液态玻璃质感。
- **热更新全面升级**：首次启动 1 秒内静默检查最新版本；新增 `auto / mirror / direct` 下载线路策略、并发延迟测速优选（GitHub 直连 + `ghfast` / `gh-proxy` / `wget.la` 加速镜像及 `jsDelivr` 元数据回退）和魔数头校验防坏包覆盖；强化双端进程退出检测与文件锁校验，确保安装/替换完全完成后再带 `--post-update` 自动重启。
- **启动与权限拉高优化**：Windows 端新增计划任务 `HighestAvailable` 高权限自启（免 UAC，拒绝时自动回退普通自启）与一键「以管理员身份重启」；无关设置保存不再重复触碰自启注册表；macOS 端升级 `LaunchAgents` 交互会话配置（`ProcessType=Interactive` / `Aqua`）与权限页一键重启引导。
- **高帧率 60 FPS 录屏与 MOV 容器支持**：帧率选项扩展至 `15 / 24 / 30 / 60 FPS`，新增标准 QuickTime `.mov` 格式（macOS `AVFileTypeQuickTimeMovie`，Windows `MF_TRANSCODE_CONTAINERTYPE` + `ftypqt  ` 封装）并将码率上限提升至 28 Mbps。
- **三大录屏模式**：托盘菜单与录屏覆盖层均新增「框选区域 / App 窗口 / 全局全屏」三模式切换；macOS 端升级 `ScreenCaptureKit SCStream` 原生硬件流水线（App 窗口模式支持被遮挡时独立录制），Windows 端新增独立高精度定时采集线程与窗口边框实时跟随/关闭自动保存。
- **稳定性与防崩溃全面加固**：修复 `OcrService` / `TranslateService` / `UpdateService` 退出标志数据竞争、修复 macOS `mac_http.mm` 下载超时/取消时的悬垂回调生命周期、为 `CaptureController` 保存弹窗加防重入锁、优化 `SingleInstanceGuard` 重启互斥等待并清理隐藏弹窗轮询定时器。

## v1.2.1 (2026-12-23)

- **修复 macOS 截图画面异常位移与点击位置跳动**：
  - 将 macOS 截图遮罩由 `Qt::Tool` 面板切换为纯无边框 `Qt::Window`，在显示前后强制按 Cocoa 坐标同步至 `NSScreenSaverWindowLevel` 全屏帧并禁用系统背景拖拽，彻底消除菜单栏/刘海钳位造成的 25–38pt 偏移。
  - 为 `CaptureOverlay` 增加坐标原点偏移不变性与分轴比例换算，并将 `mac_coords.h` / `mac_capture.mm` 与 `NSScreen.backingScaleFactor` 及 ScreenCaptureKit 源区域对齐。
- **修复双端贴图与翻译弹窗点击抖动及边界问题**：
  - 为 `PinWindow` 与 `TranslatePopup` 补齐 `3px` 拖拽死区、左键状态守护与失焦/隐藏清理，阻止 OCR 加载或标注选择态点击穿透误拖贴图。
  - 修复 `PinManager` 将左上角 `(0, 0)` 坐标误判为空导致贴图跳回屏幕中心的问题，并按高分屏比例调整点击选窗防抖阈值。
- **优化应用图标构图比例**：放大底部磨砂截图卡片（新增太阳与双峰极简画面），缩小纯白图钉移至右上角，继续保持与 `WhiteDesk` 统一的 `92.2%` 蓝底渐变圆角底板。

## v1.2.0 (2026-12-17)

- **双端应用内热更新（点击即自动替换并重启）**：
  - **Windows 安装版**：在应用内下载 `Setup.exe` 并校验 PE 文件头后，由独立后台进程等待主程序退出、执行静默无弹窗覆盖升级，并自动拉起新版 `WhitePin.exe`。
  - **Windows 便携版**：在应用内下载 `.zip` 并解压校验后，检查目录写入权限并以 `robocopy` 原位增量替换运行库与主程序（保留 `whitepin.ini`），完成后自动重启；若运行于只读或受保护目录，则自动保存至下载目录并引导手动升级。
  - **macOS 原生版**：优先拉取 `.pkg` 更新包并解压校验 `CFBundleIdentifier`；对用户可写目录直接原子替换 `.app` 并剥离隔离属性后重启；对 `/Applications` 管理员目录通过系统原生授权弹窗执行静默安装与拉起；若运行于只读 `.dmg` 镜像、`AppTranslocation` 隔离路径或拒绝授权，则平滑回退至下载目录打开安装包向导。
  - **弱网/限流兜底**：优化 GitHub Release 网页端回退解析，确保 API 限流时仍可提取「本次更新内容」与匹配安装包完成热更新。
- **修复 Windows 安装向导中文编码**：为 `packaging/WhitePin.iss` 补充 UTF-8 BOM，彻底修复英文云端构建环境中附加任务与安装结束勾选框文字乱码问题。
- **优化 macOS 配置持久化**：macOS 端将 `whitepin.ini` 固定保存在 `Application Support` 目录（并自动迁移旧版 `.app` 包内配置），避免应用内热更新替换 `.app` 时丢失原有设置。

## v1.1.1 (2026-12-17)

- **图标风格重绘（对齐 WhiteDesk 家族）**：更换为与 `WhiteDesk` 统一大小比例的满幅蓝底渐变圆角底板（`#42B4FF → #525CF0` + 顶部高光边），搭配半透明磨砂底卡与纯白 2D 扁平极简图钉，高分屏与 16/32px 托盘小图标均清晰协调。
- **新增 Windows 安装版（`.exe`）**：新增基于 Inno Setup 的 `WhitePin-v1.1.1-win64-Setup.exe` 安装程序，支持一键创建桌面快捷方式、可选开机自启、覆盖升级自动保留用户设置，同时保留免安装绿色便携版。
- **更新中心智能识别安装方式**：Windows 安装版优先匹配并下载 `.exe` 安装向导（完成后可直接启动安装），便携版优先匹配 `.zip` 压缩包；同步瘦身 macOS `.dmg`（不再重复嵌套 `.pkg`，体积减半）。

## v1.1.0 (2026-12-17)

- **图标风格升级**：参考 WhiteSee 视觉语言重绘白色连续圆角底板与钴蓝-青蓝立体图钉图标，兼顾 256px 展示质感与 32px 托盘辨识度。
- **新增 macOS 原生客户端与系统权限引导**：
  - 全量适配 macOS 14+ 原生架构：基于 `ScreenCaptureKit` 进行零残留多屏与 Retina 截图、`AXUIElement` + `CGWindowList` 实现窗口与控件级吸附、`CGEvent` 实现分栏滚动长截图、`AVAssetWriter` 原生 H.264 录屏、`Vision` 框架离线中英日韩 OCR、`Carbon` 全局快捷键、`NSURLSession` 代理感知翻译与更新下载，以及 `NSWindow` 桌面贴图置顶/鼠标穿透/防截屏隐藏与 `LaunchAgents` 开机自启。
  - 新增 macOS TCC 系统权限引导弹窗与偏好设置「系统权限」卡片：实时展示「屏幕录制」与「辅助功能」授权状态，提供一键请求授权、系统设置深链接跳转与状态刷新。
- **新增更新中心弹窗与双向设置同步**：
  - 新增统一更新弹窗，直观展示「本次更新内容」、版本更新检查与 GitHub Release 安装包后台下载进度。
  - 托盘菜单及偏好设置新增「软件更新」页，支持手动「检查更新...」，并在设置与更新弹窗之间双向实时同步「自动检查更新」与「不提示更新」开关。
- **双端 CI 与发布工作流**：新增 GitHub Actions 工作流，自动在 Windows 与 macOS 环境完成编译、24 套单元测试与便携版/DMG 封包发布。

## v1.0.0 (2026-12-03)

- 首个完整功能版本：智能截图（4×4px 元素吸附）、macOS 风格半透明标注工具栏与美化序号标注、桌面多贴图、分栏自适应自动滚动长截图、原生 MP4/GIF 区域录屏、离线 OCR 划词识别、16 家翻译接口及选区内原位覆盖翻译、深色界面主题与单实例便携部署。
