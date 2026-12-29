@echo off
setlocal
chcp 65001 >nul 2>&1
powershell -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0dev\secrets_github.ps1"
echo.
pause
