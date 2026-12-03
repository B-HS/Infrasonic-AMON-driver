#!/bin/bash
set -euo pipefail

sudo rm -rf "/Library/Audio/Plug-Ins/HAL/AmonHAL.driver"
sudo killall coreaudiod 2>/dev/null || true
rm -rf "$HOME/Applications/AmonPanel.app"
echo "AmonHAL removed"
