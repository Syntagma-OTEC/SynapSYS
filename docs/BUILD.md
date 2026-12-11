# Building & Packaging

Configurations are selected via CMake presets.

| Preset                 | What it does                                           | Where you run it |
|------------------------|--------------------------------------------------------|------------------|
| `linux-release`        | Native Linux build with the default C++ compiler       | Linux host       |
| `linux-debug`          | Same, unoptimized, for debugging                       | Linux host       |
| `linux-clang-release`  | Native Linux build with Clang                          | Linux host       |
| `linux-clang-debug`    | Same, unoptimized                                      | Linux host       |
| `windows-msvc-release` | Native Windows build with MSVC, with calls             | Windows VM       |
| `msys2-release`        | Native Windows build with MSYS2's MinGW, without calls | Windows VM       |

List them any time with `cmake --list-presets`.

## 1. Linux (native)

### Requirements

- CMake 3.21 or newer, and Ninja
- A C++17 compiler: GCC or Clang, on glibc or musl, with libstdc++ or libc++
- Qt 6.8 or newer: Core, Gui, Network, Widgets, Svg, Concurrent, Multimedia,
  MultimediaWidgets and LinguistTools; DBus optionally (see below)
- libsodium 1.0.19 or newer
- For voice (`SYNAPSYS_VOICE`, on by default): Rust 1.86 or newer with `cargo`
  (https://rustup.rs), git, `protoc`, libclang and clang 21 or newer, which
  LiveKit's libwebrtc is built for (Debian/Ubuntu `protobuf-compiler
  libclang-dev` and clang 21 from https://apt.llvm.org, Arch `protobuf clang`,
  Fedora `protobuf-compiler clang clang-devel`). The build downloads the LiveKit C++ SDK and libwebrtc, both checked
  against known hashes, and builds the SDK's FFI library from source with
  `cmake/livekit-ffi-cbr.patch`, so voice goes out at a constant bitrate
  (about 3 minutes, once). `-DLIVEKIT_FFI_LIB=<file>` uses one built that way
  elsewhere; `-DSYNAPSYS_VOICE=OFF` builds without calls. A platform or SDK
  version with no known hash stops the configure;
  `-DLIVEKIT_ALLOW_UNVERIFIED=ON` takes the download unchecked, with a warning.

Configure stops early if Qt is older than 6.8. Debian 13, Ubuntu 25.04,
Fedora 42, Alpine 3.22 and later, and Chimera Linux all have it. Ubuntu 24.04 LTS and Debian 12
ship Qt 6.4, which is too old.

Qt DBus is what keeps a remembered login in the desktop's keyring (the
Secret Service). Every distribution below includes it with Qt's base
package. A build without it still works, and keeps a remembered login in the
settings file instead, saying so on the log.

### Dependencies

**Debian 13 / Ubuntu 25.04 and later (apt)**

```bash
sudo apt install cmake ninja-build qt6-base-dev qt6-svg-dev qt6-tools-dev \
                  qt6-l10n-tools qt6-image-formats-plugins qt6-multimedia-dev \
                  qt6-wayland
```

Their libsodium is 1.0.18, older than the 1.0.19 the client needs, so build
it from its release (`packaging/linux/Dockerfile.release` does the same):

```bash
curl -LO https://download.libsodium.org/libsodium/releases/libsodium-1.0.22.tar.gz
tar -xzf libsodium-1.0.22.tar.gz && cd libsodium-1.0.22
./configure && make && sudo make install
```

**Arch / Arch-based (pacman)**

```bash
sudo pacman -S --needed cmake ninja qt6-base qt6-svg qt6-tools qt6-imageformats \
                         qt6-multimedia qt6-multimedia-ffmpeg qt6-wayland libsodium
```

**Fedora / Fedora-based (dnf)**

```bash
sudo dnf install cmake ninja-build qt6-qtbase-devel qt6-qtsvg-devel \
                  qt6-qttools-devel qt6-qtimageformats qt6-qtmultimedia-devel \
                  qt6-qtwayland libsodium-devel
```

**Alpine 3.22 and later (apk)**

```bash
sudo apk add build-base cmake samurai qt6-qtbase-dev qt6-qtsvg-dev qt6-qttools-dev \
             qt6-qtimageformats qt6-qtmultimedia-dev qt6-qtwayland libsodium-dev
```

**Chimera Linux (apk, as root)**

```bash
apk add clang cmake ninja pkgconf qt6-qtbase-devel qt6-qtsvg-devel qt6-qttools-devel \
        qt6-qtimageformats qt6-qtmultimedia-devel qt6-qtwayland libsodium-devel \
        libarchive-progs
```

`libarchive-progs` provides `tar`, which Chimera's base system does not have.

Add `clang` to any of these to build with Clang. On Chimera it is the only
compiler, and the default.

### What is only needed at runtime

Qt loads some of what the client uses as plugins, when it needs them. They
are not linked in, so nothing fails at build time without them; they are
listed above so that what you build also works.

- **Image formats** (`qt6-image-formats-plugins`, `qt6-imageformats`,
  `qt6-qtimageformats`) read and write WebP, which images in messages use.
  Without it, WebP images show as unavailable and screenshots are sent as
  PNG, uncompressed further.
- **Qt Multimedia's FFmpeg backend** plays videos sent in messages and finds
  the poster frame of a video being sent. On Arch that is the separate
  `qt6-multimedia-ffmpeg` package; elsewhere it comes with the multimedia
  package. Without a backend, videos go as plain files and cannot be played
  in the app, though they can still be saved.
- **Wayland** (`qt6-wayland`, `qt6-qtwayland`) lets the client run as a native
  Wayland window. Without it, it runs through XWayland.

### What is used when found at build time

The client builds without these; a feature is left out when its library is
missing.

- **xcb** with its Composite and shared-memory parts (`libxcb1-dev
  libxcb-composite0-dev libxcb-shm0-dev`, `libxcb`, `libxcb-devel`,
  `libxcb-dev`) lists the windows on X11 by their real titles and shares a
  window even where others cover it. Without it, Qt's own window list and
  capture are used.
- **PipeWire** (`libpipewire-0.3-dev`, `libpipewire`, `pipewire-devel`,
  `pipewire-dev`) reads a shared screen's or window's sound. Without it, Go
  live offers no sound.
- **libva** (`libva-dev`, `libva`, `libva-devel`, `libva-dev`) and the **CUDA
  toolkit** (found through `CUDA_HOME`, `/opt/cuda` or `/usr/local/cuda`; set
  `LIVEKIT_CUDA_HOME` to point elsewhere) let a camera or shared screen be
  encoded by the graphics card, as H.264: VA-API on Intel and AMD (x86_64),
  NVENC on NVIDIA. Only their headers are needed to build; their drivers are
  loaded when the app runs, so one package works with and without them
  (Intel needs `intel-media-driver`, AMD Mesa's VA-API driver, NVIDIA its
  proprietary driver). Without a usable encoder, pictures are encoded by the
  processor, as VP8. Settings > Voice and video says which one was found.
  An FFI library passed in `LIVEKIT_FFI_LIB` says what it was built with
  through `LIVEKIT_FFI_VAAPI` and `LIVEKIT_FFI_NVENC`.

### Build

```bash
cmake --preset linux-release
cmake --build --preset linux-release -j$(nproc)
```

Run the unit tests with `./runtest.sh` (debug preset), or
`./runtest.sh linux-clang-debug`. The release presets build no tests.

### With Clang

```bash
cmake --preset linux-clang-release
cmake --build --preset linux-clang-release -j$(nproc)
```

Or pass `-DCMAKE_CXX_COMPILER=clang++` to any configure. Two things to know:

- Clang must use the same C++ standard library as Qt was built with:
  libstdc++ on most distributions, libc++ on Chimera, and in each case
  Clang's default there, so there is nothing to pass. Don't add
  `-stdlib=libc++` unless Qt was built with libc++ too.
- Release builds use ThinLTO under Clang. That needs `lld` or LLVM's gold
  plugin; with neither, configure reports that LTO is not supported and the
  build goes ahead without it.

### On musl (Alpine, Chimera)

Nothing in the code depends on glibc, so a musl build is an ordinary build.
musl gives each thread a 128 KiB stack where glibc gives 8 MiB, which is
small for image decoding, math layout and Qt's own thread pools. The client
links with `-z stack-size=8388608`, which musl honours for every thread and
glibc ignores, so threads get the same 8 MiB on both.

With GCC on Alpine, Release builds go without LTO: GCC cannot inline the
checked wrappers of Alpine's fortify headers in a link-time optimized link.

A binary built against glibc does not run on musl, nor the other way round,
which is why the package name says which one it is for (see below).

### Package

```bash
cpack --preset linux-release
```

In `build/linux-release/` that makes:

- `SynapSYS_Client-<version>-linux-<cpu>.tar.gz`, or `...-linux-musl-<cpu>.tar.gz`
  from a musl build: the client with `install.sh` and `uninstall.sh`. Made
  everywhere.
- `synapsys-client_<version>_<arch>.deb`, only when building on Debian or
  Ubuntu. Its dependencies are read off the binary by `dpkg-shlibdeps`, from
  Debian's own package database, so there is nothing to make one from
  elsewhere. It recommends the platform, Wayland and image format plugins,
  which `dpkg-shlibdeps` cannot see. It installs a menu entry and icons.

Binaries in both are stripped.

A package runs on systems with the same C library, the same CPU architecture,
and libraries at least as new as the ones it was built against. One built on
Arch is linked against Arch's current Qt and will not start on a
distribution with an older one. To serve older distributions, build the
package on the oldest one you target, in a container for example.

### Install from the .tar.gz

```bash
tar -xzf SynapSYS_Client-0.9.1-linux-x86_64.tar.gz
sudo ./SynapSYS_Client-0.9.1-linux-x86_64/install.sh                      # into /usr/local
PREFIX=$HOME/.local ./SynapSYS_Client-0.9.1-linux-x86_64/install.sh       # just for you, no root
```

`install.sh` can be run from any directory. It installs the binary, its translations
and licences, a menu entry and the icons, and refreshes the menu and icon
caches if the tools for that are there. The menu entry starts the binary by
its full path, so it works from a prefix that is not on `PATH`.

Remove it again with `uninstall.sh` and the same `PREFIX`. Your settings,
messages and keys live in your home directory and are left alone.

Both scripts are plain POSIX `sh`, so they run the same with GNU, BusyBox
(Alpine) and BSD (Chimera) tools. On Chimera, `tar` comes from
`libarchive-progs`.

## 2. Windows, native build with MSVC

This is the Windows build with voice, video and streaming calls: LiveKit's
SDK for Windows is built with MSVC, so calls need the client built with it
too. (The MSYS2 build below has everything else.)

### Requirements

- **Visual Studio 2022** or its Build Tools, with the "Desktop development
  with C++" workload (MSVC v143, a Windows SDK, CMake and Ninja) and its
  optional "C++ Clang tools for Windows" component: the LiveKit FFI build
  generates bindings with libclang (`VC\Tools\Llvm\x64\bin`).
- **Qt 6.8 or later for MSVC 2022 64-bit** (`msvc2022_64` in Qt's installer),
  with Qt Multimedia and Qt Image Formats.
- **libsodium**, either from vcpkg (`vcpkg install libsodium:x64-windows`;
  `SODIUM_ROOT_DIR` is then `<vcpkg>\installed\x64-windows`) or libsodium's
  own `libsodium-<version>-stable-msvc.zip` unpacked (`SODIUM_ROOT_DIR` is the
  folder holding `include` and `x64`).
- **Rust** through rustup, with its default `stable-x86_64-pc-windows-msvc`
  toolchain, **Git for Windows** and **protoc** (`protoc-<version>-win64.zip`
  from the protobuf releases, unpacked; `PROTOC` names its `bin\protoc.exe`):
  the LiveKit FFI library is built from source, as on Linux.
- **Long paths**: the FFI build goes deep. Keep the checkout near the root
  (say `C:\src\SynapSYS`) and turn long paths on, in Git
  (`git config --global core.longpaths true`) and in Windows (the
  "Enable Win32 long paths" policy).

### Build

From an "x64 Native Tools Command Prompt for VS 2022", in the project
directory:

```bat
set CMAKE_PREFIX_PATH=C:\Qt\<version>\msvc2022_64
set SODIUM_ROOT_DIR=C:\vcpkg\installed\x64-windows
set LIBCLANG_PATH=%VCINSTALLDIR%Tools\Llvm\x64\bin
set PROTOC=C:\protoc\bin\protoc.exe
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
cmake --build --preset windows-msvc-release --target windeployqt
```

The first build downloads LiveKit's SDK and libwebrtc (both checked against
known hashes) and builds the FFI library with cargo, which takes a while;
later builds reuse them. `build\windows-msvc-release\SynapSYS.exe` then runs
in place. `cpack --preset windows-msvc-release` packs it as a zip, and as an
installer when NSIS is on `PATH`. MSVC's runtime DLLs go into the package, so
nothing has to be installed first.

Only Debug builds are not possible: the LiveKit SDK comes in Release only,
and MSVC cannot mix the two across a library boundary.

**Not on Windows yet:** a stream's own sound (Include sound in Go live reads
it from PipeWire, which is Linux only), and the graphics card's encoder
(LiveKit has none for Windows): cameras and screens are encoded by the
processor, as VP8.

## 3. Windows, native build via MSYS2

**Open the "MSYS2 MINGW64" shell specifically** (Start menu shortcut, or
`mingw64.exe` in the MSYS2 install dir), not the plain "MSYS2" shell. The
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
  mingw-w64-x86_64-ntldd
```

Then, from that same shell, in the project directory:

```bash
cmake --preset msys2-release
cmake --build --preset msys2-release
```

No toolchain file involved: `msys2-release` is a plain native-build preset
(see `CMakePresets.json`); host and target are the same compiler, so
`find_package(Qt6 ...)` and `find_package(Sodium)` (via pkg-config, which
MSYS2 sets up correctly out of the box) just resolve directly.

Deploy Qt DLLs and package it:

```bash
cmake --build --preset msys2-release --target ntldd-deploy
cpack --preset msys2-release   # NSIS installer + zip
```

`ntldd-deploy` bundles Qt's DLLs (via `windeployqt`) plus the transitive
non-Qt runtime deps `windeployqt` misses on MSYS2 (harfbuzz, pcre2, zstd,
libsodium's runtime chain, and the MinGW runtime itself:
`libgcc_s_seh-1.dll`, `libstdc++-6.dll`, `libwinpthread-1.dll`), so there's
no need to statically link the compiler runtime.

## Notes

- MSVC builds get Control Flow Guard and the CET shadow stack in optimized
  builds, on top of MSVC's own buffer checks, ASLR and DEP.
- Release, RelWithDebInfo and MinSizeRel builds get stack protector, stack
  clash protection, control-flow protection (CET on x86, BTI/PAC on
  AArch64), `_FORTIFY_SOURCE=3` and standard library assertions; on Linux
  also full RELRO and a non-executable stack, on Windows ASLR with the full
  64-bit range and DEP. Every build is position-independent, and on Linux
  gets the 8 MiB thread stack. Each flag is checked against the compiler
  and linker first, so a toolchain that lacks one builds without it instead
  of failing. The details are in `cmake/Hardening.cmake`.
- LTO is enabled by default for Release builds where supported
  (`-DENABLE_LTO=OFF` to disable).
