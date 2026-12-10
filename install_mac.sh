#!/usr/bin/env bash
set -euo pipefail

APP="${HOME}/Library/Application Support/Steam/steamapps/common/SnowRunner/SnowRunner.app"
MODE=install
for arg in "$@"; do
  case "$arg" in
    --uninstall) MODE=uninstall ;;
    *) APP="$arg" ;;
  esac
done

FW="$APP/Contents/Frameworks"
LIB="$FW/lib_MR2_SpinTires.dylib"
ORIG="$FW/lib_MR2_SpinTires_orig.dylib"
CORE="$FW/snowmap_core.dylib"
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/lib_MR2_SpinTires.dylib"
SRC_CORE="$HERE/snowmap_core.dylib"

is_ours() { grep -q "SnowMap loaded (macOS)" "$1" 2>/dev/null; }

if grep -qE "(SnowExtraKeys|SnowCamReset) loaded \(macOS\)" "$LIB" 2>/dev/null; then
  CHAINED="$FW/lib_MR2_SpinTires_extrakeys_next.dylib"
  [ -f "$CHAINED" ] || CHAINED="$FW/lib_MR2_SpinTires_snowcam_next.dylib"
  [ -f "$CHAINED" ] || { echo "SnowExtraKeys backup missing: $CHAINED. Verify game files in Steam."; exit 1; }
  LIB="$CHAINED"
fi

if [ ! -f "$LIB" ]; then
  echo "Game library not found: $LIB"
  echo "Usage: $0 [path/to/SnowRunner.app] [--uninstall]"
  exit 1
fi

if pgrep -xq SnowRunner; then
  echo "Close SnowRunner first."
  exit 1
fi

if [ "$MODE" = uninstall ]; then
  if ! is_ours "$LIB"; then
    echo "SnowMap is not installed."
    exit 0
  fi
  [ -f "$ORIG" ] || { echo "Backup missing: $ORIG. Verify game files in Steam."; exit 1; }
  mv -f "$ORIG" "$LIB"
  rm -f "$CORE"
  echo "SnowMap removed."
  exit 0
fi

[ -f "$SRC" ] || { echo "Missing $SRC"; exit 1; }
[ -f "$SRC_CORE" ] || { echo "Missing $SRC_CORE"; exit 1; }

if is_ours "$LIB"; then
  [ -f "$ORIG" ] || { echo "Backup missing: $ORIG. Verify game files in Steam, then run this again."; exit 1; }
else
  mv -f "$LIB" "$ORIG"
fi

for pair in "$SRC:$LIB" "$SRC_CORE:$CORE"; do
  cp -f "${pair%%:*}" "${pair#*:}"
  xattr -d com.apple.quarantine "${pair#*:}" 2>/dev/null || true
  codesign -f -s - "${pair#*:}" >/dev/null 2>&1 || true
done
DATA="${HOME}/Library/Application Support/SnowMap"
mkdir -p "$DATA/maps"
[ -d "$HERE/maps" ] && cp -f "$HERE/maps/"*.jpg "$DATA/maps/"
echo "SnowMap installed into $FW"
echo "Run this again after every game update."
