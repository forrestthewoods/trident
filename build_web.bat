@echo off
rem WebAssembly + WebGL2 build with Emscripten on Windows. Requires emcc on PATH
rem (install emsdk, then run emsdk_env.bat).
rem
rem   build_web.bat            release build of every example
rem   build_web.bat debug      debug build
rem
rem Output: build\web\<example>.html. Serve with: python -m http.server -d build\web 8000
setlocal enabledelayedexpansion
cd /d "%~dp0"

set OPT=-O2 -DNDEBUG
if /i "%1"=="debug" set OPT=-O0 -g

set OUT=build\web
if not exist %OUT%\obj mkdir %OUT%\obj
set CFLAGS=-std=c11 -Wall -Wextra %OPT% -Iinclude -Isrc -Ithird_party/sokol -Ithird_party/libwebp
set LDFLAGS=-sUSE_WEBGL2=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 --shell-file web/shell.html

echo building trident (wasm)
set OBJS=
for %%f in (src\*.c) do (
    call emcc %CFLAGS% -c %%f -o %OUT%\obj\%%~nf.o || exit /b 1
    set OBJS=!OBJS! %OUT%\obj\%%~nf.o
)
if exist %OUT%\libtrident.a del %OUT%\libtrident.a
call emar rcs %OUT%\libtrident.a %OBJS% || exit /b 1

for /d %%d in (examples\*) do (
    echo building %%~nxd
    rem assets listed in examples\<name>\assets.txt are embedded at the same relative path
    set ASSETS=
    if exist %%d\assets.txt (
        for /f "usebackq delims=" %%a in ("%%d\assets.txt") do set ASSETS=!ASSETS! --embed-file assets/%%a@%%a
    )
    call emcc %CFLAGS% %%d\main.c %OUT%\libtrident.a %LDFLAGS% !ASSETS! -o %OUT%\%%~nxd.html || exit /b 1
)
echo done: %OUT%\
