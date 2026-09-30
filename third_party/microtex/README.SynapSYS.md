# MicroTeX, vendored

LaTeX layout for the formulas in messages: ```math blocks and inline $`...`$.

- Upstream: https://github.com/NanoMichael/MicroTeX
- Branch `openmath`, commit `086f4eb740270b28bd0c61a0a359aea9300d61ae`
  (2024-08-06)
- License: MIT, see `LICENSE` here and `LICENSES/MicroTeX-LICENSE.txt`

## What is here

- `lib/` — the library, without its C wrapper (`lib/wrapper/`,
  `lib/microtexapi.h`) and without upstream's build files
- `platform/qt/` — the Qt backend, `graphic_qt.h` and `graphic_qt.cpp`
- `CMakeLists.txt` — ours: one static library, glyphs drawn as paths only,
  no logging, no debug drawing, no font search on disk, and none of the
  client's warning flags

The math font is not here: Latin Modern Math's `.clm2` data (metrics and
glyph outlines, from upstream's `res/lm-math/`) is in the client's resources
as `assets/math/latinmodern-math.clm2`, under the GUST Font License, see
`LICENSES/LatinModernMath-NOTICE.txt`.

## Local changes

1. `lib/microtexexport.h`: `MICROTEX_STATIC` makes `MICROTEX_EXPORT` empty, so
   the static library links on MSVC, where it would otherwise be
   `__declspec(dllimport)`.

That is the only change to upstream code. To update, copy `lib/` and
`platform/qt/graphic_qt.*` from a newer commit, drop `lib/wrapper/`,
`lib/microtexapi.h`, `meson.build` and upstream's `CMakeLists.txt` files,
re-apply the change above, and update the commit here.

## Why it is safe to feed it other people's messages

MicroTeX keeps macro definitions in one table for the whole process, so
`MathFormula::acceptable()` (in `src/ui/components/elements/Markdown/`)
refuses definitions, global settings, file access and `@` commands before
anything reaches the parser, caps length and nesting, and refuses anything
unbalanced; layouts past a size cap are dropped. Anything refused, or that
fails to parse, is shown as the code it was written as.
