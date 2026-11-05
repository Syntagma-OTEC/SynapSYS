# Third-Party Components — SynapSYS Client

SynapSYS Client is free software under the GNU Affero General Public License,
version 3 or later. Copyright (c) 2026 Syntagma. See `LICENSE`.

It incorporates the third-party components listed below. Full license texts
are in the `licenses/` directory installed alongside the application.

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

## IBM Plex Sans — SIL Open Font License 1.1

Copyright (c) 2017 IBM Corp.

Bundled as `IBMPlexSans-Regular.ttf`, `IBMPlexSans-Bold.ttf`, `IBMPlexSansCondensed-Regular.ttf`, `IBMPlexSansCondensed-SemiBold.ttf` and `IBMPlexSansCondensed-Bold.ttf`
(version 3.0, with Cyrillic and Greek), and IBM Plex Sans Arabic, Devanagari, Hebrew and Thai, each as
`IBMPlexSans<Script>-Regular.ttf`, `-SemiBold.ttf` and `-Bold.ttf`, embedded in the application resources.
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

## Emoji data — Unicode Standard

`assets/emojis.json` contains Unicode emoji code points with their names and
group classifications, used to populate the emoji picker. The emoji
themselves are rendered by whichever emoji font the user's operating system
provides; no emoji font is bundled with this application.

## Application icon and artwork

`assets/icon.png` and the theme artwork are original works.
Copyright (c) 2026 Syntagma. All rights reserved.