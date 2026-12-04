#!/bin/sh
# Build Potark on Linux: glslc + g++ (or clang++) + Vulkan headers. X11, Vulkan and ALSA are
# loaded at runtime with dlopen, so no X11/ALSA development packages are needed.
set -e
cd "$(dirname "$0")"
mkdir -p build/gen
GLSLC=${GLSLC:-glslc}
[ -n "$VULKAN_SDK" ] && [ -x "$VULKAN_SDK/bin/glslc" ] && GLSLC="$VULKAN_SDK/bin/glslc"
"$GLSLC" -O shaders/fullscreen.vert -mfmt=c -o build/gen/fullscreen.vert.inc
"$GLSLC" -O shaders/scene.frag -mfmt=c -o build/gen/scene.frag.inc
"$GLSLC" -O shaders/vis.vert -mfmt=c -o build/gen/vis.vert.inc
"$GLSLC" -O shaders/vis.frag -mfmt=c -o build/gen/vis.frag.inc
"$GLSLC" -O -DNEARPASS shaders/vis.vert -mfmt=c -o build/gen/visnear.vert.inc
"$GLSLC" -O -DNEARPASS shaders/vis.frag -mfmt=c -o build/gen/visnear.frag.inc
INC="-Ibuild/gen"
[ -n "$VULKAN_SDK" ] && INC="$INC -I$VULKAN_SDK/include"
${CXX:-g++} -std=c++17 -O2 -Wall -Wno-missing-field-initializers -Wno-class-memaccess $INC \
    src/main.cpp src/game.cpp src/lattice.cpp src/maps.cpp src/audio.cpp src/vkr.cpp src/client.cpp src/menu.cpp src/net.cpp src/platform_x11.cpp \
    -o build/potark -ldl -lpthread
sh ./build_server.sh
echo "Built build/potark"
