# Building & Packaging

Three supported configurations, selected via CMake presets.

| Preset                    | What it does                                              | Where you run it |
|----------------------------|------------------------------------------------------------|-------------------|
| `linux-release`            | Native Linux build (system Qt6 + libsodium via apt)        | Linux host        |
| `linux-debug`               | Same, unoptimized, for debugging                            | Linux host        |
| `windows-cross-release`    | Cross-compiled Windows build using MinGW-w64                | Linux host        |
| `msys2-release`             | Native Windows build via MSYS2's MinGW toolchain             | Windows VM        |

List them any time with `cmake --list-presets`.

## 1. Linux (native)

```bash
sudo apt install cmake ninja-build qt6-base-dev qt6-svg-dev qt6-tools-dev \
                  qt6-l10n-tools libsodium-dev
cmake --preset linux-release
cmake --build --preset linux-release -j$(nproc)
```

Package it:

```bash
cpack --preset linux-release        # -> .deb and .tar.gz in build/linux-release/
```

The `.deb` auto-detects its runtime dependencies (Qt6, libsodium) via `dpkg-shlibdeps`,
and installs a desktop entry + icon so the app shows up in application menus.

## 2. Windows, cross-compiled from Linux (MinGW-w64)

This needs two Qt installs: a native Linux one (to run `moc`/`uic`/`rcc` during
the build) and a Windows/MinGW one (to link against), plus libsodium cross-built
with the exact same MinGW compiler Qt was built with.

**One-time setup:**

```bash
pip install aqtinstall

# Native Qt (host tools: moc, uic, rcc, lrelease)
aqt install-qt linux desktop 6.7.2 gcc_64 -O ~/Qt

# Windows/MinGW Qt (target libraries)
aqt install-qt linux desktop 6.7.2 win64_mingw -O ~/Qt
aqt install-tool linux desktop tools_mingw90 -O ~/Qt   # must match the win64_mingw kit's compiler version

# libsodium, cross-built with that exact compiler
export PATH=~/Qt/Tools/mingw1120_64/bin:$PATH   # check the actual dir aqt installed
git clone --depth 1 https://github.com/jedisct1/libsodium.git /tmp/libsodium
cd /tmp/libsodium
./configure --host=x86_64-w64-mingw32 --prefix=$HOME/sodium-win
make -j$(nproc) && make install
```

> Use the compiler under `~/Qt/Tools/mingw*/bin`, not your distro's
> `mingw-w64` package — it must be the exact one Qt was built with or you'll
> hit ABI/link errors.

**Build:**

```bash
export MINGW_TOOLCHAIN_PREFIX=~/Qt/Tools/mingw1120_64/bin
export QT_HOST_PATH=~/Qt/6.7.2/gcc_64
export QT_MINGW_PATH=~/Qt/6.7.2/mingw_64
export SODIUM_ROOT_DIR=~/sodium-win

cmake --preset windows-cross-release
cmake --build --preset windows-cross-release -j$(nproc)
```

**Deploy Qt DLLs.** `windeployqt` is a Windows executable, so run it either
inside the VM against the built `.exe`, or via Wine on Linux:

```bash
wine ~/Qt/6.7.2/mingw_64/bin/windeployqt.exe build/windows-cross-release/SynapSYS_Client.exe
```

(If a `windeployqt`/`windeployqt6` binary is reachable at configure time,
`cmake --build --preset windows-cross-release --target windeployqt` does
this automatically.)

`libsodium.dll` from `~/sodium-win/bin` isn't a Qt library, so
`windeployqt` won't grab it — copy it next to the `.exe` yourself.

Package it (NSIS installer + zip):

```bash
cpack --preset windows-cross-release   # needs makensis available (mingw-w64-tools or `sudo apt install nsis`)
```

## 3. Windows, native build via MSYS2 (recommended over #2 if you have it)

This isn't cross-compiling - it runs on the Windows VM itself, using
MSYS2's own MinGW toolchain. It's the easier of the two Windows paths:
`pacman` ships Qt6, libsodium, and the compiler all built together, so
there's no ABI-matching, no separate host-Qt-for-moc/uic setup, and no
manually cross-building sodium.

**Open the "MSYS2 UCRT64" shell specifically** (Start menu shortcut, or
`ucrt64.exe` in the MSYS2 install dir) - not the plain "MSYS2" shell. The
base MSYS shell provides a Cygwin-style POSIX layer (where `sys/socket.h`
would actually exist), which is exactly what `SecureLayer.h` no longer
depends on; UCRT64/MINGW64 target native Win32 like a normal Windows build
should. MINGW64 (older CRT) works the same way if you'd rather use that.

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

Deploy Qt DLLs and package it, same as any Windows build:

```bash
cmake --build --preset msys2-release --target ntlld-deploy
cpack --preset msys2-release   # NSIS installer + zip; pacman -S mingw-w64-ucrt-x86_64-nsis if makensis is missing
```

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