# Building & Packaging

Two supported configurations, selected via CMake presets.

| Preset          | What it does                                          | Where you run it |
|-------------------|---------------------------------------------------------|--------------------|
| `linux-release`   | Native Linux build (system Qt6 + libsodium via apt)     | Linux host         |
| `linux-debug`     | Same, unoptimized, for debugging                          | Linux host         |
| `msys2-release`   | Native Windows build via MSYS2's MinGW toolchain           | Windows VM         |

List them any time with `cmake --list-presets`.

## 1. Linux (native)

Install the dependencies for your distro:

**Debian / Ubuntu (apt)**

```bash
sudo apt install cmake ninja-build qt6-base-dev qt6-svg-dev qt6-tools-dev \
                  qt6-l10n-tools libsodium-dev
```

**Arch / Arch-based (pacman)**

```bash
sudo pacman -S --needed cmake ninja qt6-base qt6-svg qt6-tools libsodium
```

**Fedora / Fedora-based (dnf)**

```bash
sudo dnf install cmake ninja-build qt6-qtbase-devel qt6-qtsvg-devel \
                  qt6-qttools-devel libsodium-devel
```

Then configure and build:

```bash
cmake --preset linux-release
cmake --build --preset linux-release -j$(nproc)
```

Package it:

```bash
cpack --preset linux-release        # -> .deb and .tar.gz in build/linux-release/
```

The `.deb` auto-detects its runtime dependencies (Qt6, libsodium) via `dpkg-shlibdeps`,
and installs a desktop entry + icon so the app shows up in application menus.

## 2. Windows, native build via MSYS2

**Open the "MSYS2 MINGW64" shell specifically** (Start menu shortcut, or
`mingw64.exe` in the MSYS2 install dir) - not the plain "MSYS2" shell. The
base MSYS shell provides a Cygwin-style POSIX layer (where `sys/socket.h`
would actually exist), which is exactly what `SecureLayer.h` no longer
depends on; MINGW64 targets native Win32 like a normal Windows build
should. UCRT64 (newer CRT) works the same way if you'd rather use that instead.

```bash
pacman -S --needed \
  mingw-w64-x86_64-toolchain \
  mingw-w64-x86_64-cmake \
  mingw-w64-x86_64-ninja \
  mingw-w64-x86_64-qt6-base \
  mingw-w64-x86_64-qt6-svg \
  mingw-w64-x86_64-qt6-tools \
  mingw-w64-x86_64-libsodium \
  mingw-w64-x86_64-nsis \
  mingw-w64-x86_64-ntlld
```

Then, from that same shell, in the project directory:

```bash
cmake --preset msys2-release
cmake --build --preset msys2-release
```

No toolchain file involved - `msys2-release` is a plain native-build
preset (see `CMakePresets.json`); host and target are the same compiler,
so `find_package(Qt6 ...)` and `find_package(Sodium)` (via pkg-config,
which MSYS2 sets up correctly out of the box) just resolve directly.

Deploy Qt DLLs and package it:

```bash
cmake --build --preset msys2-release --target ntlld-deploy
cpack --preset msys2-release   # NSIS installer + zip; pacman -S mingw-w64-x86_64-nsis if makensis is missing
```

`ntldd-deploy` bundles Qt's DLLs (via `windeployqt`) plus the transitive
non-Qt runtime deps `windeployqt` misses on MSYS2 - harfbuzz, pcre2, zstd,
libsodium's runtime chain, and the MinGW runtime itself
(`libgcc_s_seh-1.dll`, `libstdc++-6.dll`, `libwinpthread-1.dll`) - so
there's no need to statically link the compiler runtime.

## Notes

- Hardening flags (`-fstack-protector-strong`, `_FORTIFY_SOURCE`,
  `-Wl,-z,relro,-z,now`) now only apply to Release/RelWithDebInfo builds, and
  the RELRO/BIND_NOW linker flags are skipped on Windows since they're an
  ELF-only concept that MinGW's linker doesn't support.
- LTO is enabled by default for Release builds where supported
  (`-DENABLE_LTO=OFF` to disable).
- `assets/` is still copied next to the binary post-build for convenience,
  but note everything the app actually loads at runtime (`dark.qss`,
  `icon.png`, `emojis.json`, `smile.svg`) is embedded via `resources.qrc`
  and read from Qt's `:/` virtual filesystem — so that copy step isn't
  load-bearing and can be dropped if you don't need it for something else.