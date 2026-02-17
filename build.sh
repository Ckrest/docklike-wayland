#!/bin/bash
# Build and install docklike-wayland to the correct multiarch location
# Usage: .system/build.sh

set -e
cd "$(dirname "$0")/.."

echo "Building docklike-wayland..."
make -j$(nproc)

echo "Installing to multiarch location..."
sudo -A cp src/.libs/libdocklike.so /usr/lib/x86_64-linux-gnu/xfce4/panel/plugins/

echo "Done. Restart panel with: xfce4-panel --restart"
