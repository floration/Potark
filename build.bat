@echo off
rem Build Potark on Windows: glslc (Vulkan SDK) + MinGW-w64 g++. No other dependencies.
setlocal
cd /d "%~dp0"
if not exist build\gen mkdir build\gen
set GLSLC=glslc
if defined VULKAN_SDK set GLSLC="%VULKAN_SDK%\Bin\glslc.exe"
%GLSLC% -O shaders\fullscreen.vert -mfmt=c -o build\gen\fullscreen.vert.inc || exit /b 1
%GLSLC% -O shaders\scene.frag -mfmt=c -o build\gen\scene.frag.inc || exit /b 1
%GLSLC% -O shaders\vis.vert -mfmt=c -o build\gen\vis.vert.inc || exit /b 1
%GLSLC% -O shaders\vis.frag -mfmt=c -o build\gen\vis.frag.inc || exit /b 1
%GLSLC% -O -DNEARPASS shaders\vis.vert -mfmt=c -o build\gen\visnear.vert.inc || exit /b 1
%GLSLC% -O -DNEARPASS shaders\vis.frag -mfmt=c -o build\gen\visnear.frag.inc || exit /b 1
set INC=-Ibuild\gen
if defined VULKAN_SDK set INC=%INC% -I"%VULKAN_SDK%\Include"
g++ -std=c++17 -O2 -Wall -Wno-missing-field-initializers -Wno-class-memaccess %INC% src\main.cpp src\game.cpp src\lattice.cpp src\maps.cpp src\audio.cpp src\vkr.cpp src\client.cpp src\menu.cpp src\net.cpp src\platform_win32.cpp -o build\Potark.exe -static -luser32 -lgdi32 -lwinmm -lws2_32 || exit /b 1
g++ -std=c++17 -O2 -Wall -Wno-missing-field-initializers -Wno-class-memaccess src\server.cpp src\game.cpp src\lattice.cpp src\maps.cpp src\net.cpp -o build\PotarkServer.exe -static -lws2_32 -lwinmm || exit /b 1
echo Built build\Potark.exe and build\PotarkServer.exe
