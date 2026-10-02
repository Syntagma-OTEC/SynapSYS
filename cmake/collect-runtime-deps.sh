#!/usr/bin/env bash
# Copies the full recursive DLL dependency closure of $1 into $2, including
# the dependencies of every plugin DLL already deployed under $2 (windeployqt
# puts those in subfolders). Skips DLLs that live under C:\Windows (always
# present on target).
set -euo pipefail

EXE="$1"
DEST="$2"

if ! command -v ntldd >/dev/null 2>&1; then
    echo "error: ntldd not found. Install it with:" >&2
    echo "  pacman -S \${MINGW_PACKAGE_PREFIX}-ntldd" >&2
    exit 1
fi

# Copies the dependencies of one binary into $DEST. The greps are wrapped so
# that "no match" does not trip pipefail.
copy_deps() {
    local target="$1"
    ntldd -R "$target" \
        | { grep '=>' || true; } \
        | { grep -v 'not found' || true; } \
        | sed -E 's/^.*=> *//; s/ *\(0x[0-9a-fA-F]+\) *$//' \
        | { grep -viE '^[a-zA-Z]:[\\/]+windows[\\/]' || true; } \
        | while IFS= read -r dll; do
            if [ ! -f "$dll" ]; then
                echo "warning: dependency not found on disk, skipping: $dll" >&2
                continue
            fi
            # Already deployed (windeployqt put it here): nothing to copy.
            if [ "$dll" -ef "$DEST/${dll##*[\\/]}" ]; then
                continue
            fi
            cp -uv "$dll" "$DEST"
          done
}

count_dlls() {
    find "$DEST" -type f -iname '*.dll' | wc -l
}

copy_deps "$EXE"

# A copied DLL can itself pull in more DLLs, and plugins sit in subfolders,
# so rescan everything under $DEST until a pass adds nothing.
for _ in 1 2 3 4 5 6 7 8; do
    before="$(count_dlls)"
    while IFS= read -r -d '' bin; do
        copy_deps "$bin"
    done < <(find "$DEST" -type f -iname '*.dll' -print0)
    after="$(count_dlls)"
    [ "$before" -eq "$after" ] && break
done
