# 一键清理并构建 Sub2API Desktop (C++17 + Qt 6.11.2 MinGW + CMake + Ninja)
param(
    [switch]$Clean,
    [switch]$SkipTests,
    [string]$QtPrefix = "D:\Qt\6.11.2\mingw_64",
    [string]$MingwBin = "D:\Qt\Tools\mingw1310_64\bin",
    [string]$CmakeBin = "D:\Qt\Tools\CMake_64\bin",
    [string]$NinjaBin = "D:\Qt\Tools\Ninja"
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$OutputBuildDir = Join-Path $ProjectRoot "build"

# Qt 6 MinGW moc.exe 无法向含中文路径写入自动生成的 moc_*.cpp，自动切换到纯 ASCII 临时构建目录
$hasNonAscii = $ProjectRoot -match '[^\x00-\x7F]'
$FullTemp = (Get-Item $env:TEMP).FullName
$BuildDir = if ($hasNonAscii) { Join-Path $FullTemp "Sub2API-Desktop-build" } else { $OutputBuildDir }

$env:PATH = "$QtPrefix\bin;$MingwBin;$CmakeBin;$NinjaBin;$env:PATH"

if ($Clean) {
    foreach ($dir in @($BuildDir, $OutputBuildDir)) {
        if (Test-Path $dir) {
            Write-Host "[清理] 删除旧构建目录: $dir" -ForegroundColor Yellow
            Remove-Item -Recurse -Force $dir
        }
    }
}

if (-not (Test-Path (Join-Path $BuildDir "CMakeCache.txt"))) {
    Write-Host "[1/3] 配置 CMake (Ninja + MinGW) -> $BuildDir" -ForegroundColor Cyan
    cmake -S $ProjectRoot -B $BuildDir -G Ninja `
        -DCMAKE_BUILD_TYPE=Release `
        -DCMAKE_PREFIX_PATH="$QtPrefix" `
        -DCMAKE_CXX_COMPILER="$MingwBin\g++.exe"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} else {
    Write-Host "[1/3] 复用已有 CMake 配置 -> $BuildDir" -ForegroundColor Cyan
}

Write-Host "[2/3] 编译 Sub2APIDesktop 与 Sub2APITests..." -ForegroundColor Cyan
cmake --build $BuildDir --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($hasNonAscii) {
    New-Item -ItemType Directory -Force -Path $OutputBuildDir | Out-Null
    Copy-Item -Force (Join-Path $BuildDir "Sub2APIDesktop.exe") (Join-Path $OutputBuildDir "Sub2APIDesktop.exe")
    Copy-Item -Force (Join-Path $BuildDir "Sub2APITests.exe") (Join-Path $OutputBuildDir "Sub2APITests.exe")
    if (Test-Path (Join-Path $OutputBuildDir "sql")) {
        Remove-Item -Recurse -Force (Join-Path $OutputBuildDir "sql")
    }
    Copy-Item -Recurse -Force (Join-Path $ProjectRoot "sql") (Join-Path $OutputBuildDir "sql")
}

if (-not $SkipTests) {
    Write-Host "[3/3] 运行 Qt Test 自动化测试..." -ForegroundColor Cyan
    ctest --test-dir $BuildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host "`n构建与测试全部通过！可执行文件位于: $OutputBuildDir\Sub2APIDesktop.exe" -ForegroundColor Green
