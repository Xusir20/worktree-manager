$ErrorActionPreference = "Stop"

$RootDir = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$BuildDir = Join-Path $RootDir "build-win-release"
$DistDir = Join-Path $RootDir "dist-win"

Write-Host "开始配置并编译 WorktreeManager (Windows Release)..."
cmake -S $RootDir -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build $BuildDir

Write-Host "开始运行核心单元测试..."
$env:QT_QPA_PLATFORM = "offscreen"
ctest --test-dir $BuildDir --output-on-failure

if (Test-Path $DistDir) {
    Remove-Item -Recurse -Force $DistDir
}
New-Item -ItemType Directory -Path $DistDir | Out-Null

$ExePath = Join-Path $BuildDir "WorktreeManager.exe"
Copy-Item $ExePath $DistDir

$WinDeployQt = Get-Command windeployqt -ErrorAction SilentlyContinue
if ($WinDeployQt) {
    Write-Host "开始使用 windeployqt 打包 Qt 运行时依赖..."
    & $WinDeployQt.Source --release --no-translations (Join-Path $DistDir "WorktreeManager.exe")
} else {
    Write-Warning "未在 PATH 中找到 windeployqt，请确保 Qt bin 目录已加入环境变量。"
}

Write-Host "Windows 构建完成: $DistDir\WorktreeManager.exe"
