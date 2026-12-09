# Third-Party Components — SynapSYS Client

SynapSYS Client is free software under the GNU Affero General Public License,
version 3 or later. Copyright (c) 2026 Syntagma. See `LICENSE`.

It incorporates the third-party components listed below, and sounds made for
it by Cytoxic under their own license (see "Sounds" at the end). Full license
texts are in the `licenses/` directory installed alongside the application,
and in the app under User Settings › About › Show license texts.

A package also carries `BUNDLED.txt` beside this file: every library and
plugin in it, with the section below that covers it. Packaging fails when one
has none (`packaging/bundled.txt`, `cmake/BundleNotices.cmake`).

## Qt 6 — GNU Lesser General Public License v3.0

Copyright (C) The Qt Company Ltd. and other contributors.

This application uses the Qt framework (modules: Core, Gui, Network, Widgets,
Svg, Concurrent, Multimedia, MultimediaWidgets, and DBus on Linux) under the
LGPL version 3.

Qt is used **unmodified** and is **dynamically linked**. You may replace the
Qt libraries distributed with this application with your own build, and you
may reverse engineer and debug this application to the extent necessary to
debug such modifications — see Section 4 of `LICENSE`. This satisfies
LGPLv3 section 4(d)(1).

- Homepage: https://www.qt.io
- Complete corresponding source for the Qt version used here is available
  from https://download.qt.io/official_releases/qt/
- License texts: `licenses/LGPL-3.0.txt` and `licenses/GPL-3.0.txt`

Qt's libraries and plugins carry third-party code of their own. In the
Windows package, which ships Qt, those are FreeType, HarfBuzz, zlib,
libjpeg-turbo, PCRE2, libpng, libtiff, libwebp, MD4C, double-conversion and
libb2, each under its own license: `licenses/Qt-third-party.txt`. Portions of
this software are copyright © The FreeType Project (www.freetype.org). All
rights reserved. Qt lists them all in "Licenses Used in Qt" on doc.qt.io.

> Static linking of Qt would replace the obligation above with one requiring
> distribution of relinkable object files (LGPLv3 4(d)(0)). This build is
> dynamically linked deliberately. Do not change that without review.

## FFmpeg — GNU Lesser General Public License v2.1 or later

Copyright (c) the FFmpeg developers.

Qt Multimedia plays videos and their sound through FFmpeg's libraries, as Qt
ships them. Used unmodified and dynamically linked.

- Homepage: https://ffmpeg.org
- License: LGPL version 2.1 or later
- License text: `licenses/LGPL-2.1.txt`

## libsodium — ISC License

Copyright (c) 2013-present Frank Denis.

Used for all cryptographic primitives. Used unmodified.

- Homepage: https://libsodium.org
- License text: `licenses/libsodium-LICENSE.txt`

## LiveKit client SDK — Apache License 2.0

Copyright 2023 LiveKit, Inc.

Carries calls, voice and streams: the C++ SDK and its FFI library, built from
LiveKit's Rust SDK with one change, `cmake/livekit-ffi-cbr.patch` (Opus at a
constant bitrate, and stereo kept). Dynamically linked.

- Homepage: https://github.com/livekit/client-sdk-cpp
- License text and notice: `licenses/LiveKit-LICENSE.txt`

## Rust crates in the LiveKit FFI library — each under its own license

The FFI library is built here from LiveKit's Rust SDK and the crates it
links, about two hundred, most under MIT or Apache 2.0; a few under the MPL
2.0 (uniffi), whose source comes with the package. The build writes the list
from what cargo linked (`cmake/CrateNotices.cmake`).

- List: `licenses/livekit-ffi/CRATES.txt`, also under About
- License texts: `licenses/livekit-ffi/crates/`, and the standard texts
  beside the list for crates that carry none
- MPL 2.0 sources: `licenses/livekit-ffi/source/`

## Protocol Buffers — BSD 3-Clause License

Copyright 2008 Google Inc.

Built into the LiveKit C++ SDK's library, which speaks to its FFI library in
protobuf messages.

- Homepage: https://protobuf.dev
- License text: `licenses/protobuf-LICENSE.txt`

## Abseil — Apache License 2.0

Copyright The Abseil Authors.

Built into the LiveKit C++ SDK's library, as Protocol Buffers uses it.

- Homepage: https://abseil.io
- License text: `licenses/Apache-2.0.txt`

## spdlog and {fmt} — MIT License

Copyright (c) 2016 Gabi Melman; copyright (c) 2012 - present, Victor
Zverovich and {fmt} contributors.

Built into the LiveKit C++ SDK's library, for its log.

- Homepages: https://github.com/gabime/spdlog, https://fmt.dev
- License texts: `licenses/spdlog-LICENSE.txt`, `licenses/fmt-LICENSE.txt`

## WebRTC — BSD 3-Clause License

Copyright (c) 2011, The WebRTC project authors.

Built into the LiveKit SDK's libraries, with the components it bundles (among
them Opus, libvpx, libyuv and BoringSSL), each under its own license. Used
unmodified.

- Homepage: https://webrtc.org
- License texts, WebRTC's and those of everything it bundles:
  `licenses/WebRTC-LICENSE.txt`

## Mesa — MIT License (Windows)

Copyright (C) 1999-2007 Brian Paul and the Mesa authors.

`opengl32sw.dll`: Mesa's software OpenGL renderer, as Qt builds and ships it,
for computers without an OpenGL driver. LLVM is built into it (Apache 2.0
with LLVM exceptions).

- Homepage: https://mesa3d.org
- License texts: `licenses/Mesa-LICENSE.txt`, `licenses/Apache-2.0.txt`

## Microsoft redistributables (Windows)

The Visual C++ runtime (`msvcp140*.dll`, `vcruntime140*.dll`) and the
Direct3D shader compilers Qt deploys (`d3dcompiler_47.dll`, `dxcompiler.dll`,
`dxil.dll`): Microsoft's redistributable files, under Microsoft's terms, not
this application's license.

- Notice: `licenses/Microsoft-redistributables.txt`

## PipeWire — MIT License (Linux)

Copyright © 2018 Wim Taymans.

Reads a stream's own sound on Linux: one program's, or every program's but
this app's. The system's library, dynamically linked, used unmodified.

- Homepage: https://pipewire.org
- License text: `licenses/PipeWire-COPYING.txt`

## IBM Plex Sans and IBM Plex Mono — SIL Open Font License 1.1

Copyright (c) 2017 IBM Corp.

Bundled as `IBMPlexSans-Regular.ttf`, `IBMPlexSans-Bold.ttf`, `IBMPlexSansCondensed-Regular.ttf`, `IBMPlexSansCondensed-SemiBold.ttf` and `IBMPlexSansCondensed-Bold.ttf`
(version 3.0, with Cyrillic and Greek), and IBM Plex Sans Arabic, Devanagari, Hebrew and Thai, each as
`IBMPlexSans<Script>-Regular.ttf`, `-SemiBold.ttf` and `-Bold.ttf`, and IBM Plex Mono (version 2.5.0) as
`IBMPlexMono-Regular.ttf`, `-Medium.ttf` and `-SemiBold.ttf`, embedded in the application resources.
Used unmodified and not renamed.

- Homepage: https://github.com/IBM/plex
- License text: `licenses/OFL-IBM-Plex.txt`

## MicroTeX — MIT License

Copyright (c) 2020 Nano Michael.

Lays out and draws the LaTeX formulas in messages. Vendored as source in
`third_party/microtex/` and statically linked; one small change for static
builds on MSVC, described in `third_party/microtex/README.SynapSYS.md`.

- Homepage: https://github.com/NanoMichael/MicroTeX
- License text: `licenses/MicroTeX-LICENSE.txt`

## QR Code generator — MIT License

Copyright (c) Project Nayuki.

Draws the QR code of a contact link ("Share my contact"). Vendored as source
in `third_party/qrcodegen/` (the library's C++ version, unchanged) and
statically linked; see `third_party/qrcodegen/README.SynapSYS.md`.

- Homepage: https://www.nayuki.io/page/qr-code-generator-library
- License text: `licenses/qrcodegen-LICENSE.txt`

## Latin Modern Math — GUST Font License

Copyright 2012–2014 B. Jackowski, P. Strzelczyk and P. Pianowski, on behalf of
the TeX Users Groups.

The math font formulas are drawn in, embedded in the application resources as
`latinmodern-math.clm2`: MicroTeX's conversion of the font's metrics and glyph
outlines, taken unmodified from MicroTeX's `res/lm-math/`. The font itself is
not bundled.

- License texts: `licenses/GUST-FONT-LICENSE.txt`, which places the font
  under `licenses/LPPL-1.3c.txt`, the LaTeX Project Public License; the
  font's own notice is `licenses/LatinModernMath-NOTICE.txt`
  https://www.latex-project.org/lppl/

## Emoji data — Unicode License v3

Copyright © 1991-2026 Unicode, Inc.

`assets/emojis.json` contains Unicode emoji code points with their names and
group classifications, used to populate the emoji picker. The emoji
themselves are rendered by whichever emoji font the user's operating system
provides; no emoji font is bundled with this application.

- License text: `licenses/Unicode-3.0.txt`

## Sounds — Creative Commons Attribution-NonCommercial-ShareAlike 4.0

Made by Cytoxic, https://cytoxic.nl/.

The thirteen sounds in `assets/sounds/` (notifications, the call ring, joining
and leaving calls, mute and deafen, streams), embedded in the application
resources. They are **not** covered by the GNU AGPL that covers the rest of
this application: they are licensed under CC BY-NC-SA 4.0. In short, they may
be shared and adapted with credit to Cytoxic, under the same license, and
**not for commercial purposes**: a build that includes them may not be sold.
Anyone who wants to sell the application must replace them, or get Cytoxic's
permission.

- License text: `licenses/CC-BY-NC-SA-4.0.txt`
  https://creativecommons.org/licenses/by-nc-sa/4.0/

## Application icon and artwork

`assets/icon.png` and the theme artwork are original works.
Copyright (c) 2026 Syntagma. All rights reserved.