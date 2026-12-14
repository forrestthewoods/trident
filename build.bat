@echo off
rem Native Windows build (Direct3D 11) with MSVC. Run from a
rem "x64 Native Tools Command Prompt for VS" (cl.exe must be on PATH).
rem
rem   build.bat            release build of the library and every example
rem   build.bat debug      debug build
rem
rem Output: build\native\trident.lib and build\native\<example>.exe
setlocal enabledelayedexpansion
cd /d "%~dp0"

set OPT=/O2 /DNDEBUG
if /i "%1"=="debug" set OPT=/Od /Zi

set OUT=build\native
if not exist %OUT%\obj mkdir %OUT%\obj
set CFLAGS=/nologo /std:c11 /W3 %OPT% /Iinclude /Isrc /Ithird_party\sokol /Ithird_party\libwebp /D_CRT_SECURE_NO_WARNINGS
set LIBS=kernel32.lib user32.lib gdi32.lib shell32.lib d3d11.lib dxgi.lib

echo building trident
for %%f in (src\*.c) do (
    cl %CFLAGS% /c %%f /Fo%OUT%\obj\%%~nf.obj || exit /b 1
)
lib /nologo /out:%OUT%\trident.lib %OUT%\obj\*.obj || exit /b 1

for /d %%d in (examples\*) do (
    echo building %%~nxd
    cl %CFLAGS% %%d\main.c %OUT%\trident.lib /Fo%OUT%\obj\%%~nxd_main.obj /Fe%OUT%\%%~nxd.exe /link %LIBS% || exit /b 1
)
rem examples open assets relative to the executable (see src\tri_file.c)
xcopy /E /I /Q /Y assets %OUT%\assets >nul
echo done: %OUT%\
