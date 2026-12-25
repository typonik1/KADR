@echo off
setlocal
set PYTHONPATH=C:\BOTS\_toolchain
set PY=C:\Users\USER\AppData\Local\Programs\Python\Python312\python.exe
set SRC=%~1
set OUT=%~2
if "%SRC%"=="" set SRC=C:\BOTS\KADR
if "%OUT%"=="" set OUT=C:\BOTS\_build\out
if not exist "%OUT%" mkdir "%OUT%"
set ZIG_GLOBAL_CACHE_DIR=C:\BOTS\_build\zigcache
set ZIG_LOCAL_CACHE_DIR=C:\BOTS\_build\zigcache-local
pushd "%SRC%"
"%PY%" -m ziglang c++ -target x86_64-windows-gnu -std=c++20 -O2 -DUNICODE -D_UNICODE -DNOMINMAX -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -Wall -Wno-unused-function -Wno-unknown-pragmas -Wl,--subsystem,windows -municode -static -s main.cpp app.rc -o "%OUT%\Kadr.exe" -lcomdlg32 -lgdiplus -lole32 -lshell32 -luuid -lcomctl32 -ladvapi32 -lgdi32 -luser32 > "%OUT%\build.log" 2>&1 < nul
echo exit=%ERRORLEVEL% >> "%OUT%\build.log"
popd
