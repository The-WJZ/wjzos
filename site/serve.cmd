@echo off
rem WJZOS site + update/registration server (used by the logon scheduled task)
rem Serves the official site, the ISO images and /api/latest on ports 80 + 8080.
set "PATH=E:\toolchain\msys64\clang64\bin;%PATH%"
cd /d "E:\wjzos\build-test"
"E:\toolchain\msys64\clang64\bin\python.exe" reg_server.py 80 8080 >> "%TEMP%\wjzos-site.log" 2>&1
