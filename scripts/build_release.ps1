param([switch]$Clean, [switch]$Package)

$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $Root "build"
$PrimaryDistDir = Join-Path $Root "dist\WhitePin"
$FallbackDistDir = Join-Path $Root "dist\WhitePin_new"
$QtPrefix = if ($env:QT_PREFIX) { $env:QT_PREFIX } else { "C:\Qt\6.8.3\msvc2022_64" }
$QtBin = Join-Path $QtPrefix "bin"
$CMakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
$CMakeBin = if ($CMakeCmd) { Split-Path -Parent $CMakeCmd.Source } else { "C:\Program Files\CMake\bin" }
$NinjaCmd = Get-Command ninja -ErrorAction SilentlyContinue
$NinjaBin = if ($NinjaCmd) { Split-Path -Parent $NinjaCmd.Source } else { Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages\Ninja-build.Ninja_Microsoft.Winget.Source_8wekyb3d8bbwe" }
$VsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$Vcvars = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if (Test-Path $VsWhere) {
    $vsPath = & $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsPath) {
        $cand = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
        if (Test-Path $cand) { $Vcvars = $cand }
    }
}

$RulesNinja = Join-Path $BuildDir "CMakeFiles\rules.ninja"
$ZhPrefix = "msvc_deps_prefix = $([char]0x6CE8)$([char]0x610F): $([char]0x5305)$([char]0x542B)$([char]0x6587)$([char]0x4EF6):  "
$EnPrefix = "msvc_deps_prefix = Note: including file: "
function Test-RulesPrefixValid([string]$Path) {
    if (-not (Test-Path $Path)) { return $false }
    $lines = [System.IO.File]::ReadAllLines($Path, [System.Text.Encoding]::UTF8)
    $line = $lines | Where-Object { $_ -like "msvc_deps_prefix = *" } | Select-Object -First 1
    return ($line -eq $ZhPrefix) -or ($line -eq $EnPrefix)
}

$NeedClean = [bool]$Clean
if (-not $NeedClean -and (Test-Path $RulesNinja) -and -not (Test-RulesPrefixValid $RulesNinja)) {
    Write-Host "==> Corrupted Ninja msvc_deps_prefix detected; forcing clean rebuild..."
    $NeedClean = $true
}
if ($NeedClean -and (Test-Path $BuildDir)) {
    Remove-Item -Recurse -Force $BuildDir
}

Write-Host "==> Configuring & Building Release..."
$cmd = @"
set "PATH=$CMakeBin;$NinjaBin;$QtBin;%PATH%"
call "$Vcvars" >nul
cmake -S "$Root" -B "$BuildDir" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QtPrefix"
if errorlevel 1 exit /b 1
cmake --build "$BuildDir"
if errorlevel 1 exit /b 1
"@

$cmdFile = Join-Path $env:TEMP "whitepin_build.cmd"
Set-Content -Path $cmdFile -Value $cmd -Encoding ASCII
& cmd /c "`"$cmdFile`""
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }

if (-not (Test-RulesPrefixValid $RulesNinja)) {
    throw "Invalid msvc_deps_prefix in rules.ninja; header dependency tracking broken."
}
$depsOut = & (Join-Path $NinjaBin "ninja.exe") -C "$BuildDir" -t deps "CMakeFiles/WhitePin.dir/src/main.cpp.obj"
if (-not ($depsOut -match "#deps [1-9]\d*")) {
    throw "Ninja deps check failed for main.cpp.obj: $($depsOut -join ' ')"
}
Write-Host "==> Verified Ninja header dependency tracking: $($depsOut | Select-Object -First 1)"

Write-Host "==> Running Unit & Integration Tests..."
$env:PATH = "$QtBin;$env:PATH"
& (Join-Path $BuildDir "whitepin_tests.exe")
if ($LASTEXITCODE -ne 0) { throw "whitepin_tests.exe failed with exit code $LASTEXITCODE" }

$runningProcs = @(Get-CimInstance Win32_Process -Filter "Name='WhitePin.exe'" -ErrorAction SilentlyContinue)
$runningDirs = @($runningProcs | ForEach-Object {
    if ($_.ExecutablePath) { (Split-Path -Parent $_.ExecutablePath).TrimEnd('\').ToLowerInvariant() }
})

$SavedIniContent = $null
foreach ($cand in @($runningProcs | ForEach-Object { if ($_.ExecutablePath) { Split-Path -Parent $_.ExecutablePath } }) + @($PrimaryDistDir, $FallbackDistDir)) {
    $ini = Join-Path $cand "whitepin.ini"
    if (Test-Path $ini) {
        $SavedIniContent = Get-Content -Path $ini -Raw -Encoding UTF8
        break
    }
}
if ($null -eq $SavedIniContent) {
    foreach ($legacyDir in @($PrimaryDistDir, (Join-Path $Root "dist\SnapPin"))) {
        $legacyIni = Join-Path $legacyDir "snappin.ini"
        if (Test-Path $legacyIni) {
            $SavedIniContent = Get-Content -Path $legacyIni -Raw -Encoding UTF8
            break
        }
    }
}

$DistDir = $PrimaryDistDir
foreach ($cand in @($PrimaryDistDir, $FallbackDistDir, (Join-Path $Root "dist\WhitePin_stage"))) {
    if ($runningDirs -notcontains $cand.TrimEnd('\').ToLowerInvariant()) {
        $DistDir = $cand
        break
    }
}
if ($runningProcs.Count -gt 0) {
    Write-Host "==> Running WhitePin instance detected (PID: $(($runningProcs.ProcessId) -join ', ')); deploying safely to $DistDir..."
}

Write-Host "==> Deploying Portable Package to $DistDir..."
if (Test-Path $DistDir) {
    Remove-Item -Recurse -Force $DistDir
}
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
Copy-Item (Join-Path $BuildDir "WhitePin.exe") $DistDir -Force

$windeployqt = Join-Path $QtBin "windeployqt.exe"
& $windeployqt --release --no-translations --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler --no-compiler-runtime --skip-plugin-types generic,networkinformation,tls,iconengines --exclude-plugins qsvg,qsvgicon (Join-Path $DistDir "WhitePin.exe")
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed with exit code $LASTEXITCODE" }

$crtDir = Get-ChildItem "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC" -Directory -ErrorAction SilentlyContinue |
    Sort-Object Name -Descending |
    ForEach-Object { Join-Path $_.FullName "x64\Microsoft.VC143.CRT" } |
    Where-Object { Test-Path $_ } |
    Select-Object -First 1
if (-not $crtDir) {
    throw "MSVC x64 CRT redist folder (Microsoft.VC143.CRT) not found."
}
$crtDlls = @("vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll")
foreach ($dll in $crtDlls) {
    $srcDll = Join-Path $crtDir $dll
    if (-not (Test-Path $srcDll)) {
        throw "Missing required VC++ runtime DLL: $srcDll"
    }
    Copy-Item $srcDll $DistDir -Force
}

$usageText = @"
WhitePin 便携版 - 使用与分发说明 (v1.3.6 Windows 64-bit)
==========================================================

1. 免安装直接使用
   - 请将整个 WhitePin 文件夹解压到任意不含特殊限制的目录（务必保留同目录的 DLL 与 imageformats/platforms/styles 子文件夹）。
   - 双击 WhitePin.exe 启动后程序将在右下角系统托盘运行，左键点击托盘图标或按快捷键即可截图。
   - 若首次运行弹出“Windows 已保护你的电脑”无数字签名提示，点击“更多信息” -> “仍要运行”即可。
   - 本发行包已内置 Qt 与 VC++ 运行库，接收方电脑（Windows 10 / 11 64 位）无需额外安装运行环境。

2. 常用默认快捷键（可在托盘右键 -> 偏好设置中自定义）
   - F1            ：开始智能截图（支持窗口及 4x4 px 级元素吸附，滚轮/Tab 可逐层切换边界）
   - F3            ：剪贴板贴图 / 将当前选区贴到桌面
   - Shift + F3    ：显示 / 隐藏全部桌面贴图
   - Ctrl + Alt + T：解除全部贴图的鼠标穿透
   - 截图中按 O    ：离线 OCR 识别选中区域中英文文字
   - 截图中按 T    ：选区内原位覆盖翻译（按 Tab 切换原文/译文对照；Shift+T 可开独立弹窗）
   - 贴图上按 Space：打开二次标注；滚轮缩放，Ctrl+滚轮调透明度，双击贴图默认关闭

3. 滚动长截图与区域录屏
   - 截图工具栏支持横向分栏自适应滚动长截图（中间局部滚动窗口亦可自动拼接）与区域录屏（原生 MP4 H.264 / GIF）。

4. 翻译接口配置
   - 默认提供“Google 翻译（免费免密钥）”并自动继承系统网络代理。
   - 右键托盘“偏好设置 -> 翻译引擎”可切换阿里通义 (Qwen-MT)、DeepSeek、硅基流动、智谱 GLM、Google Gemini、OpenAI、Claude、Azure Translator、DeepL、百度翻译等官方接口，填写自有密钥后点击“测试翻译连接”即可启用。
"@
[System.IO.File]::WriteAllText((Join-Path $DistDir "使用说明.txt"), $usageText, [System.Text.UTF8Encoding]::new($true))

if ($null -ne $SavedIniContent) {
    Set-Content -Path (Join-Path $DistDir "whitepin.ini") -Value $SavedIniContent -Encoding UTF8 -NoNewline
}

Write-Host "==> Verifying Deployed Footprint..."
$bloated = Get-ChildItem $DistDir -Filter "Qt6*.dll" | Where-Object {
    $_.Name -match "Qt6(Svg|Network|Qml|Quick|WebEngine|Pdf|Multimedia|Sql|Xml)"
}
if ($bloated) {
    throw "Unexpected bloated Qt DLLs found: $($bloated.Name -join ', ')"
}

$exeSizeMB = [math]::Round((Get-Item (Join-Path $DistDir "WhitePin.exe")).Length / 1MB, 2)
$totalBytes = (Get-ChildItem $DistDir -Recurse -File | Measure-Object -Property Length -Sum).Sum
$totalMB = [math]::Round($totalBytes / 1MB, 2)

Write-Host "DEPLOY_DIR=$DistDir"
Write-Host "WhitePin.exe: $exeSizeMB MB"
Write-Host "Total Portable Folder: $totalMB MB"
Get-ChildItem $DistDir -File | Select-Object Name, @{N='SizeKB';E={[math]::Round($_.Length/1KB, 1)}} | Format-Table -AutoSize

if ($Package) {
    $stageRoot = Join-Path $env:TEMP "WhitePin_release_stage"
    $stageApp = Join-Path $stageRoot "WhitePin"
    if (Test-Path $stageRoot) {
        Remove-Item -Recurse -Force $stageRoot
    }
    New-Item -ItemType Directory -Force -Path $stageApp | Out-Null
    Copy-Item (Join-Path $DistDir "*") $stageApp -Recurse -Force
    Remove-Item (Join-Path $stageApp "whitepin.ini") -Force -ErrorAction SilentlyContinue
    Remove-Item (Join-Path $stageApp "snappin.ini") -Force -ErrorAction SilentlyContinue

    $zipPath = Join-Path (Join-Path $Root "dist") "WhitePin-v1.3.6-win64-portable.zip"
    if (Test-Path $zipPath) {
        Remove-Item -Force $zipPath
    }
    Compress-Archive -Path $stageApp -DestinationPath $zipPath -CompressionLevel Optimal -Force
    Remove-Item -Recurse -Force $stageRoot

    $zipSizeMB = [math]::Round((Get-Item $zipPath).Length / 1MB, 2)
    $zipHash = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash
    Write-Host "PACKAGE_ZIP=$zipPath"
    Write-Host "PACKAGE_MB=$zipSizeMB"
    Write-Host "PACKAGE_SHA256=$zipHash"

    $iscc = (Get-Command iscc -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -First 1)
    if (-not $iscc) {
        foreach ($cand in @("C:\Program Files (x86)\Inno Setup 6\ISCC.exe", "C:\Program Files\Inno Setup 6\ISCC.exe", "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe")) {
            if (Test-Path $cand) { $iscc = $cand; break }
        }
    }
    $issPath = Join-Path $Root "packaging\WhitePin.iss"
    if ($iscc -and (Test-Path $issPath)) {
        $relSrc = (Resolve-Path $DistDir).Path
        if ($relSrc.StartsWith($Root, [System.StringComparison]::OrdinalIgnoreCase)) {
            $relSrc = $relSrc.Substring($Root.Length).TrimStart('\')
        }
        & $iscc "/DMyAppVersion=1.3.6" "/DSourceDistDir=$relSrc" "/DOutputSetupDir=dist" $issPath
        if ($LASTEXITCODE -ne 0) { throw "ISCC setup compilation failed with exit code $LASTEXITCODE" }
        $setupPath = Join-Path (Join-Path $Root "dist") "WhitePin-v1.3.6-win64-Setup.exe"
        if (Test-Path $setupPath) {
            Write-Host "PACKAGE_SETUP=$setupPath"
            Write-Host "PACKAGE_SETUP_MB=$([math]::Round((Get-Item $setupPath).Length / 1MB, 2))"
            Write-Host "PACKAGE_SETUP_SHA256=$((Get-FileHash -Path $setupPath -Algorithm SHA256).Hash)"
        }
    } else {
        Write-Host "==> Inno Setup (ISCC.exe) not found locally; skipping Setup.exe (built by GitHub Actions)."
    }
}
