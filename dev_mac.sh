#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

APP="${1:-${HOME}/Library/Application Support/Steam/steamapps/common/SnowRunner/SnowRunner.app}"
FW="$APP/Contents/Frameworks"
LIB="$FW/lib_MR2_SpinTires.dylib"
if grep -qE "(SnowExtraKeys|SnowCamReset) loaded \(macOS\)" "$LIB" 2>/dev/null; then
  LIB="$FW/lib_MR2_SpinTires_extrakeys_next.dylib"
  [ -f "$LIB" ] || LIB="$FW/lib_MR2_SpinTires_snowcam_next.dylib"
fi

cmake --build build-mac

if ! grep -q "SnowMap loaded (macOS)" "$LIB" 2>/dev/null; then
  echo "Loader not installed. Run ./build_mac.sh && dist-mac/install_mac.sh first."
  exit 1
fi

sign_into() {
  local tmp="$1/.$(basename "$2").tmp"
  cp -f "$3" "$tmp"
  codesign -f -s - "$tmp" >/dev/null 2>&1 || true
  mv -f "$tmp" "$2"
}

SIGN_DIR="$(mktemp -d)"
trap 'rm -rf "$SIGN_DIR"' EXIT
cp -f build-mac/lib_MR2_SpinTires.dylib "$SIGN_DIR/lib_MR2_SpinTires.dylib"
codesign -f -s - "$SIGN_DIR/lib_MR2_SpinTires.dylib" >/dev/null 2>&1 || true

if ! cmp -s "$SIGN_DIR/lib_MR2_SpinTires.dylib" "$LIB"; then
  if pgrep -xq SnowRunner; then
    echo "Loader changed: quit SnowRunner and run ./dev_mac.sh again."
    exit 1
  fi
  cp -f "$SIGN_DIR/lib_MR2_SpinTires.dylib" "$LIB"
  sign_into "$FW" "$FW/snowmap_core.dylib" build-mac/snowmap_core.dylib
  echo "Loader and core installed."
  exit 0
fi

sign_into "$FW" "$FW/snowmap_core.dylib" build-mac/snowmap_core.dylib
echo "Core pushed$(pgrep -xq SnowRunner && echo '; game reloads it in ~2 s')."
