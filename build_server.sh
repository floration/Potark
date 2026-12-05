#!/bin/sh
# Build the headless Potark dedicated server. Needs only a C++17 compiler (no Vulkan, no display).
set -e
cd "$(dirname "$0")"
mkdir -p build
${CXX:-g++} -std=c++17 -O2 -Wall -Wno-missing-field-initializers -Wno-class-memaccess \
    src/server.cpp src/game.cpp src/lattice.cpp src/maps.cpp src/net.cpp -o build/potark_server
echo "Built build/potark_server"
