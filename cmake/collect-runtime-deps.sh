#!/usr/bin/env bash
# Copies the full recursive DLL dependency closure of $1 into $2,
# skipping DLLs that live under C:\Windows (always present on target).
set -euo pipefail

EXE="$1"
DEST="$2"

if ! command -v ntldd >/dev/null 2>&1; then
    echo "error: ntldd not found. Install it with:" >&2
    echo "  pacman -S \${MINGW_PACKAGE_PREFIX}-ntldd" >&2
    exit 1
fi

ntldd -R "$EXE" \
    | grep '=>' \
    | grep -v 'not found' \
    | sed -E 's/^.*=> *//; s/ *\(0x[0-9a-fA-F]+\) *$//' \
    | grep -viE '^[a-zA-Z]:[\\/]+windows[\\/]' \
    | while IFS= read -r dll; do
        if [ -f "$dll" ]; then
            cp -uv "$dll" "$DEST"
        else
            echo "warning: dependency not found on disk, skipping: $dll" >&2
        fi
      done