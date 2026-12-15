@echo off
rem Regenerates src\shaders\*.glsl.h from src\shaders\*.glsl with sokol-shdc.
rem Only needed after editing a .glsl file; the generated headers are committed.
setlocal
cd /d "%~dp0\.."
set SHDC=tools\bin\win32\sokol-shdc.exe
if not exist %SHDC% (
    echo fetching sokol-shdc...
    if not exist tools\bin\win32 mkdir tools\bin\win32
    curl -fsSL -o %SHDC% https://raw.githubusercontent.com/floooh/sokol-tools-bin/master/bin/win32/sokol-shdc.exe || exit /b 1
)
for %%f in (src\shaders\*.glsl) do (
    echo sokol-shdc %%f
    %SHDC% --input %%f --output %%f.h --slang glsl410:glsl300es:hlsl5:metal_macos --ifdef --no-log-cmdline || exit /b 1
)
rem ShaderMaterial shaders used by the library
for %%f in (src\shaders\materials\*.glsl) do (
    python tools\compile_shader_material.py %%f || exit /b 1
)
