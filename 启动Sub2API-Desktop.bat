@echo off
chcp 65001 >nul
setlocal EnableExtensions

title 启动 Sub2API Desktop
cd /d "%~dp0"

set "DIST_EXE=%~dp0dist\Sub2APIDesktop.exe"
set "BUILD_EXE=%~dp0build\Sub2APIDesktop.exe"

if exist "%DIST_EXE%" (
    echo 正在启动 Sub2API Desktop ^(绿色独立版^)...
    start "" "%DIST_EXE%"
    exit /b 0
)

if exist "%BUILD_EXE%" (
    echo 未检测到 dist 发布包，正在使用 build 版本启动...
    set "PATH=D:\Qt\6.11.2\mingw_64\bin;D:\Qt\Tools\mingw1310_64\bin;%PATH%"
    start "" "%BUILD_EXE%"
    exit /b 0
)

echo [提示] 未找到已编译的 Sub2APIDesktop.exe，正在自动执行编译与打包...
powershell -ExecutionPolicy Bypass -File "%~dp0scripts\build.ps1" -Clean
if errorlevel 1 (
    echo [错误] 编译失败，请查看上方报错信息。
    pause
    exit /b 1
)
powershell -ExecutionPolicy Bypass -File "%~dp0scripts\package.ps1"
if errorlevel 1 (
    echo [错误] 打包失败，请查看上方报错信息。
    pause
    exit /b 1
)

start "" "%DIST_EXE%"
exit /b 0
