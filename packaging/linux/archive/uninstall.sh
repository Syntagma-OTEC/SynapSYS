#!/usr/bin/env bash
set -e

PREFIX="${PREFIX:-/usr/local}"

echo "Removing SynapSYS Client from $PREFIX..."

rm -f \
    "$PREFIX/bin/SynapSYS_Client"

rm -rf \
    "$PREFIX/share/SynapSYS_Client"

rm -f \
    "$PREFIX/share/applications/synapsys.desktop"

rm -f \
    "$PREFIX/share/icons/hicolor/256x256/apps/synapsys.png"


# Update desktop database if available
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$PREFIX/share/applications" || true
fi

echo
echo "SynapSYS Client removed successfully."