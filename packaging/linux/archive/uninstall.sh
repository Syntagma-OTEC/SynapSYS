#!/bin/sh
# Removes what install.sh installed. Use the same PREFIX it was installed with:
#
#   sudo ./uninstall.sh                    from /usr/local
#   PREFIX=$HOME/.local ./uninstall.sh     from your own prefix
#
# Your settings, messages and keys are not touched: they live in your home
# directory, not under PREFIX.
#
# Plain POSIX sh, like install.sh, for GNU, BusyBox and BSD userlands alike.
set -eu

PREFIX="${PREFIX:-/usr/local}"
NAME=SynapSYS_Client

if [ ! -e "$PREFIX/bin/$NAME" ] && [ ! -e "$PREFIX/share/$NAME" ]; then
    echo "SynapSYS Client is not installed in $PREFIX; nothing to remove."
    exit 0
fi
if [ ! -w "$PREFIX" ]; then
    echo "error: $PREFIX is not writable. Run it with sudo." >&2
    exit 1
fi

echo "Removing SynapSYS Client from $PREFIX..."

rm -f "$PREFIX/bin/$NAME"
rm -rf "$PREFIX/lib/$NAME"
rm -rf "$PREFIX/share/$NAME"
rm -f "$PREFIX/share/applications/synapsys.desktop"
rm -f "$PREFIX"/share/icons/hicolor/*/apps/synapsys.png

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q "$PREFIX/share/applications" || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f "$PREFIX/share/icons/hicolor" || true
fi

echo
echo "SynapSYS Client removed successfully."
