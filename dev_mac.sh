#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

APP="${1:-${HOME}/Library/Application Support/Steam/steamapps/common/SnowRunner/SnowRunner.app}"
FW="$APP/Contents/Frameworks"

cmake --build build-mac

if ! grep -q "SnowMap loaded (macOS)" "$FW/lib_MR2_SpinTires.dylib" 2>/dev/null; then
  echo "Loader not installed. Run ./build_mac.sh && dist-mac/install_mac.sh first."
  exit 1
fi

TMP="$FW/.snowmap_core.dylib.tmp"
cp -f build-mac/snowmap_core.dylib "$TMP"
codesign -f -s - "$TMP" >/dev/null 2>&1 || true
mv -f "$TMP" "$FW/snowmap_core.dylib"

if ! cmp -s build-mac/lib_MR2_SpinTires.dylib "$FW/lib_MR2_SpinTires.dylib"; then
  if pgrep -xq SnowRunner; then
    echo "Core pushed. Loader changed too: restart the game after running install_mac.sh."
  else
    cp -f build-mac/lib_MR2_SpinTires.dylib "$FW/lib_MR2_SpinTires.dylib"
    codesign -f -s - "$FW/lib_MR2_SpinTires.dylib" >/dev/null 2>&1 || true
    echo "Core and loader installed."
  fi
else
  echo "Core pushed$(pgrep -xq SnowRunner && echo '; game reloads it in ~2 s')."
fi
