#!/usr/bin/env bash
# Installs the SynapSYS client from this unpacked archive.
#
#   sudo ./install.sh                      system-wide, into /usr/local
#   PREFIX=$HOME/.local ./install.sh       for you alone, no root needed
#
# Uninstall with uninstall.sh and the same PREFIX.
set -euo pipefail

# Everything is relative to the archive, wherever the script is run from.
cd "$(dirname "$(readlink -f "$0")")"

PREFIX="${PREFIX:-/usr/local}"
NAME=SynapSYS_Client

if [ ! -x "bin/$NAME" ]; then
    echo "error: bin/$NAME is missing; run this from inside the unpacked archive." >&2
    exit 1
fi

# Refused up front, not half way through with some files already copied.
mkdir -p "$PREFIX" 2>/dev/null || true
if [ ! -w "$PREFIX" ]; then
    echo "error: $PREFIX is not writable. Run it with sudo, or install for yourself:" >&2
    echo "  PREFIX=\$HOME/.local $0" >&2
    exit 1
fi

echo "Installing SynapSYS Client to $PREFIX..."

install -Dm755 "bin/$NAME" "$PREFIX/bin/$NAME"

# Translations, licences and assets, which the binary finds relative to
# itself. Replaced, not merged, so nothing an older version shipped lingers.
# Copied rather than archived, so the files belong to whoever installs them
# and not to whoever unpacked the archive.
rm -rf "$PREFIX/share/$NAME"
mkdir -p "$PREFIX/share/$NAME"
cp -R "share/$NAME/." "$PREFIX/share/$NAME/"
chmod -R u=rwX,go=rX "$PREFIX/share/$NAME"

# The menu entry runs the binary by its full path, so it works from a
# prefix that is not on PATH.
mkdir -p "$PREFIX/share/applications"
while IFS= read -r line; do
    case "$line" in
        Exec=*) printf 'Exec="%s/bin/%s"\n' "$PREFIX" "$NAME" ;;
        *)      printf '%s\n' "$line" ;;
    esac
done < share/applications/synapsys.desktop > "$PREFIX/share/applications/synapsys.desktop"
chmod 644 "$PREFIX/share/applications/synapsys.desktop"

for icon in share/icons/hicolor/*/apps/synapsys.png; do
    install -Dm644 "$icon" "$PREFIX/$icon"
done

# Menus and icon themes cache what they found; refresh what is there to refresh.
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q "$PREFIX/share/applications" || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f "$PREFIX/share/icons/hicolor" || true
fi

echo
echo "SynapSYS Client installed successfully."
case ":$PATH:" in
    *":$PREFIX/bin:"*) echo "Start it from your application menu, or run: $NAME" ;;
    *)                 echo "Start it from your application menu, or run: $PREFIX/bin/$NAME" ;;
esac
