# QR Code generator (Nayuki), vendored

Draws the QR code of a contact link ("Share my contact", Phase 17b), in the
app and with no web service.

- Upstream: https://www.nayuki.io/page/qr-code-generator-library
  (https://github.com/nayuki/QR-Code-generator), the C++ version (`cpp/`)
- License: MIT, see `LICENSE` here and `LICENSES/qrcodegen-LICENSE.txt`

## What is here

- `qrcodegen.hpp`, `qrcodegen.cpp` — the library: segments, the encoder and
  the bit buffer, no demo and no test programs
- `CMakeLists.txt` — ours: one static library, none of the client's warning
  flags

## Local changes

None to the encoder. The client encodes one byte segment at error correction
level M with boostEcl off (`encodeSegments(..., Ecc::MEDIUM, 1, 40, -1,
false)`), so the level stays M as Phase 17b asks; `tests/tst_qrcodegen.cpp`
checks versions, sizes, finder patterns, format bits and the timing lines.
