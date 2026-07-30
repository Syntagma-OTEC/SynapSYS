# Building & Packaging

Three supported configurations, selected via CMake presets:

| Preset                    | What it does                                              | Where you run it |
|----------------------------|------------------------------------------------------------|-------------------|
| `linux-release`            | Native Linux build (system Qt6 + libsodium via apt)        | Linux host        |
| `linux-debug`               | Same, unoptimized, for debugging                            | Linux host        |
| `windows-cross-release`    | Cross-compiled Windows build using MinGW-w64                | Linux host        |
| `windows-native-release`   | Native Windows build using vcpkg                             | Windows VM        |

List them any time with `cmake --list-presets`.

## 1. Linux (native)

### Install packages:

#### Arch:
```bash
sudo pacman -S cmake ninja qt6-base qt6-svg qt6-tools libsodium
```

#### Debian:
```bash
sudo apt install cmake ninja-build qt6-base-dev qt6-svg-dev qt6-tools-dev qt6-l10n-tools libsodium-dev
```

### Build:
```bash
cmake --preset linux-release
cmake --build --preset linux-release -j$(nproc)
```

### Package:
```bash
cpack --preset linux-release        # -> .deb and .tar.gz in build/linux-release/
```

### Install:
#### CMake Install:
```bash
sudo cmake --install build/linux-release
```

#### .deb Install:
```bash
sudo dpkg -i build/linux-release/SynapSYS_Client-x.x.x-Linux.deb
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

## 3. Windows (native, inside your VM)

Given you already have GPU-passthrough VM access, this path avoids all the
ABI-matching above and is generally the path of least resistance for local
dev/testing on Windows:

1. Install Qt 6.7.x via the [Qt online installer](https://www.qt.io/download-qt-installer) (MSVC or MinGW kit + CMake + Ninja).
2. Install [vcpkg](https://github.com/microsoft/vcpkg), then `vcpkg install libsodium:x64-windows`.
3. Set `VCPKG_ROOT` to your vcpkg checkout.

```powershell
cmake --preset windows-native-release
cmake --build --preset windows-native-release
windeployqt build\windows-native-release\SynapSYS_Client.exe
cpack --preset windows-native-release
```

## Notes

- `sodium` is now located via `cmake/FindSodium.cmake`, which tries (in
  order) vcpkg's config package, pkg-config, then a manual search hinted by
  `SODIUM_ROOT_DIR`. No more relying on the linker finding a bare `-lsodium`.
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
