@echo off
chcp 65001 >nul
title 墨水屏服务
cd /d "%~dp0"

rem 端口已被占用 -> 服务已在跑，直接打开网页
powershell -NoProfile -Command "if (Get-NetTCPConnection -LocalPort 8765 -State Listen -ErrorAction SilentlyContinue) { exit 0 } else { exit 1 }"
if not errorlevel 1 goto open

echo 正在启动渲染服务...
start "EPD-Render" /min cmd /c "python -u tools\render.py --serve"
timeout /t 3 >nul

:open
start "" http://127.0.0.1:8765/
exit
