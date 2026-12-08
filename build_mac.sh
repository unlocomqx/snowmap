#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
git submodule update --init --recursive
cmake -S . -B build-mac -G Ninja -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build build-mac
rm -rf dist-mac SnowMap-mac.zip && mkdir -p dist-mac
cp build-mac/lib_MR2_SpinTires.dylib build-mac/snowmap_core.dylib install_mac.sh README.md LICENSE dist-mac/
cp -R maps dist-mac/maps
chmod +x dist-mac/install_mac.sh
cd dist-mac && zip -qr ../SnowMap-mac.zip . && cd ..
echo "dist-mac/ and SnowMap-mac.zip ready"
