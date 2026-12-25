@echo off
chcp 65001 >nul
setlocal EnableExtensions

title 关闭 Sub2API Desktop
cd /d "%~dp0"

set "NO_PAUSE=0"
for %%A in (%*) do (
    if /i "%%~A"=="--no-pause" set "NO_PAUSE=1"
)

echo ==================================================
echo   Sub2API Desktop 一键关闭脚本
echo ==================================================
echo.

tasklist /FI "IMAGENAME eq Sub2APIDesktop.exe" 2>nul | find /I "Sub2APIDesktop.exe" >nul
if errorlevel 1 (
    echo Sub2API Desktop 当前未运行。
    goto :done
)

echo [1/2] 正在向 Sub2API Desktop 发送优雅关闭信号（清理网关、SQLite 与内存密钥）...
taskkill /IM Sub2APIDesktop.exe >nul 2>&1
ping -n 3 127.0.0.1 >nul

tasklist /FI "IMAGENAME eq Sub2APIDesktop.exe" 2>nul | find /I "Sub2APIDesktop.exe" >nul
if not errorlevel 1 (
    echo [2/2] 窗口存在弹窗未响应优雅退出，正在强制结束进程...
    taskkill /F /IM Sub2APIDesktop.exe >nul 2>&1
    ping -n 2 127.0.0.1 >nul
)

tasklist /FI "IMAGENAME eq Sub2APIDesktop.exe" 2>nul | find /I "Sub2APIDesktop.exe" >nul
if errorlevel 1 (
    echo.
    echo Sub2API Desktop 已成功关闭。
) else (
    echo.
    echo [错误] 无法关闭 Sub2APIDesktop.exe，请在任务管理器中手动结束。
    if "%NO_PAUSE%"=="0" pause
    exit /b 1
)

:done
echo.
if "%NO_PAUSE%"=="0" pause
exit /b 0
