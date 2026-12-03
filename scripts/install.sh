#!/bin/bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DRIVER="$ROOT/build/AmonHAL.driver"
DEST="/Library/Audio/Plug-Ins/HAL/AmonHAL.driver"

if [[ ! -d "$DRIVER" ]]; then
  echo "build first: make" >&2
  exit 1
fi

IDENTITY="${CODE_SIGN_IDENTITY:-}"
if [[ -z "$IDENTITY" ]]; then
  IDENTITY="$(security find-identity -v -p codesigning \
    | awk -F'"' '/Developer ID Application/ { print $2; exit }')"
fi
if [[ -z "$IDENTITY" ]]; then
  echo "no Developer ID Application identity found" >&2
  exit 1
fi

codesign --force --options runtime --sign "$IDENTITY" "$DRIVER"

sudo mkdir -p /Library/Audio/Plug-Ins/HAL
sudo rm -rf "$DEST"
sudo cp -R "$DRIVER" /Library/Audio/Plug-Ins/HAL/
sudo killall coreaudiod 2>/dev/null || true

if [[ -d "$ROOT/build/panel/Release/AmonPanel.app" ]]; then
  mkdir -p "$HOME/Applications"
  rm -rf "$HOME/Applications/AmonPanel.app"
  cp -R "$ROOT/build/panel/Release/AmonPanel.app" "$HOME/Applications/"
  echo "panel installed to ~/Applications/AmonPanel.app"
fi

echo "AmonHAL installed to $DEST"
