@echo off
chcp 65001 >nul 2>&1
title WJZOS ISO Builder

echo.
echo  ==========================================
echo    WJZOS ISO Builder (Windows)
echo  ==========================================
echo.
echo   1. WSL mode [Recommended]
echo   2. Docker mode
echo   3. Git Bash mode
echo   4. Exit
echo.

set /p choice="Select [1-4]: "

if "%choice%"=="1" goto :wsl
if "%choice%"=="2" goto :docker
if "%choice%"=="3" goto :gitbash
if "%choice%"=="4" goto :eof
echo Invalid choice
pause
goto :eof

:wsl
echo.
echo Starting WSL build...
powershell -ExecutionPolicy Bypass -File "%~dp0build-iso-windows.ps1" -Mode WSL
pause
goto :eof

:docker
echo.
echo Starting Docker build...
powershell -ExecutionPolicy Bypass -File "%~dp0build-iso-windows.ps1" -Mode Docker
pause
goto :eof

:gitbash
echo.
echo Starting Git Bash build...
powershell -ExecutionPolicy Bypass -File "%~dp0build-iso-windows.ps1" -Mode GitBash
pause
goto :eof