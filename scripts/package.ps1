# 使用 windeployqt 生成免 Qt 开发环境即可独立运行的绿色发布包 (dist/)
param(
    [string]$QtPrefix = "D:\Qt\6.11.2\mingw_64",
    [string]$MingwBin = "D:\Qt\Tools\mingw1310_64\bin"
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $ProjectRoot "build"
$DistDir = Join-Path $ProjectRoot "dist"
$ExePath = Join-Path $BuildDir "Sub2APIDesktop.exe"

if (-not (Test-Path $ExePath)) {
    throw "未找到 $ExePath，请先运行 scripts\build.ps1 完成编译。"
}

$env:PATH = "$QtPrefix\bin;$MingwBin;$env:PATH"

if (Test-Path $DistDir) {
    Get-ChildItem -Path $DistDir -Exclude "data" | Remove-Item -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

Copy-Item $ExePath (Join-Path $DistDir "Sub2APIDesktop.exe")
Copy-Item -Recurse (Join-Path $ProjectRoot "sql") (Join-Path $DistDir "sql")

Write-Host "正在调用 windeployqt 收集 Qt 6 与 MinGW 运行时依赖..." -ForegroundColor Cyan
& "$QtPrefix\bin\windeployqt.exe" --release --compiler-runtime --no-translations (Join-Path $DistDir "Sub2APIDesktop.exe")

# 确保 MinGW C++ 运行时 DLL 随包分发
foreach ($dll in @("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll")) {
    $src = Join-Path $MingwBin $dll
    if (Test-Path $src) {
        Copy-Item -Force $src (Join-Path $DistDir $dll)
    }
}

Write-Host "`n独立运行发布包已生成：$DistDir" -ForegroundColor Green
Write-Host "直接双击 $DistDir\Sub2APIDesktop.exe 即可在未安装 Qt 的 Windows 机器上独立运行。" -ForegroundColor Green
