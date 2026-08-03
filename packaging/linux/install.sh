#!/usr/bin/env bash
set -e

PREFIX="${PREFIX:-/usr/local}"

echo "Installing SynapSYS Client to $PREFIX..."

# Binary
install -Dm755 \
    bin/SynapSYS_Client \
    "$PREFIX/bin/SynapSYS_Client"

# Application data
mkdir -p "$PREFIX/share/SynapSYS_Client"
cp -a \
    share/SynapSYS_Client/. \
    "$PREFIX/share/SynapSYS_Client/"

# Desktop entry
install -Dm644 \
    share/applications/synapsys.desktop \
    "$PREFIX/share/applications/synapsys.desktop"

# Icon
install -Dm644 \
    share/icons/hicolor/256x256/apps/synapsys.png \
    "$PREFIX/share/icons/hicolor/256x256/apps/synapsys.png"


# Update desktop database if available
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$PREFIX/share/applications" || true
fi

echo
echo "SynapSYS Client installed successfully."
echo
echo "Run it with:"
echo "  SynapSYS_Client"