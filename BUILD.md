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
                  qt6-l10n-tools qt6-image-formats-plugins qt6-multimedia-dev \
                  libsodium-dev
```

**Arch / Arch-based (pacman)**

```bash
sudo pacman -S --needed cmake ninja qt6-base qt6-svg qt6-tools qt6-imageformats \
                         qt6-multimedia qt6-multimedia-ffmpeg libsodium
```

**Fedora / Fedora-based (dnf)**

```bash
sudo dnf install cmake ninja-build qt6-qtbase-devel qt6-qtsvg-devel \
                  qt6-qttools-devel qt6-qtimageformats qt6-qtmultimedia-devel \
                  libsodium-devel
```

The image formats package is what reads and writes WebP, which images in
messages use. It is only needed at runtime; without it, WebP images show as
unavailable and screenshots are sent as PNG, uncompressed further.

Qt Multimedia plays videos sent in messages, and finds the poster frame of a
video being sent. Its FFmpeg backend is what does the decoding: on Arch that
is the separate `qt6-multimedia-ffmpeg` package, elsewhere it comes with the
multimedia package. Without a backend, videos go as plain files and cannot be
played in the app, though they can still be saved.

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
  mingw-w64-x86_64-qt6-imageformats \
  mingw-w64-x86_64-qt6-multimedia \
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