#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
git submodule update --init --recursive
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake
cmake --build build
rm -rf dist && mkdir -p dist/SnowMap
cp build/SnowMap.asi build/dinput8.dll install_minimap.bat README.md LICENSE dist/
cd dist && zip -qr ../SnowMap.zip . && cd ..
echo "dist/ and SnowMap.zip ready"
