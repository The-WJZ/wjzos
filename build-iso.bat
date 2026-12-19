@echo off
chcp 65001 >nul 2>&1
title WJZOS One-Click ISO Build
cd /d "%~dp0"

set "BASH="
if exist "E:\toolchain\msys64\usr\bin\bash.exe" set "BASH=E:\toolchain\msys64\usr\bin\bash.exe"
if not defined BASH if exist "C:\msys64\usr\bin\bash.exe" set "BASH=C:\msys64\usr\bin\bash.exe"
if not defined BASH if exist "C:\Program Files\Git\bin\bash.exe" set "BASH=C:\Program Files\Git\bin\bash.exe"
if not defined BASH goto nobash

echo.
echo  =============================================
echo    WJZOS build: kernel + initrd + bootable ISO
echo  =============================================
echo    bash: %BASH%
echo.

taskkill /F /IM qemu-system-x86_64.exe >nul 2>&1

set "ARG="
if /i "%~1"=="clean" set "ARG=clean"

"%BASH%" -lc "cd /e/wjzos && bash build-test/oneclick.sh %ARG%"
set "RC=%ERRORLEVEL%"

echo.
if not "%RC%"=="0" goto failed
echo  OK. output: build-test\wjzos-initrd.iso
if exist "%~dp0build" explorer "%~dp0build"
pause
exit /b 0

:failed
echo  FAILED, exit code %RC%. log: /tmp/wjzos-oneclick.log
pause
exit /b %RC%

:nobash
echo  bash.exe not found. Install MSYS2 to E:\toolchain\msys64 or edit this file.
pause
exit /b 1
