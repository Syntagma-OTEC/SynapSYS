/**
 * @file NCCrypt.h
 * @brief Multi-layer Unicode text obfuscation (NOT a security boundary on its own).
 * @author SashexSRB
 *
 * All operations are reversible and support full Unicode text, expressed as UTF-8
 * encoded std::string. Rotor seeds, positions, steps, and Caesar shift are all derived
 * from a shared key. The per-message nonce is generated using libsodium's CSPRNG.
 *
 * v5 (std::string port): the original QString implementation operated on UTF-16 code
 * units and reassembled surrogate pairs into code points by hand before every
 * transform. Since std::string here is UTF-8, that surrogate-pair handling is gone
 * entirely -- input is decoded straight to a vector<char32_t> of code points once, all
 * three layers operate on code points, and the result is re-encoded to UTF-8 once at
 * the end. This is a strictly simpler and equally-reversible replacement; it does NOT
 * change wire compatibility with the QString version as long as both sides agree on the
 * same key, since the underlying rotor/caesar math (still keyed the same way, still
 * done in 64-bit -- see v4 hotfix notes below) is applied to the same sequence of code
 * points either way.
 *
 * v4 hotfix (carried over): enigmaProcess's subtract-chain and caesarShift both did
 * their arithmetic in 32-bit `uint`. That was safe back when offset/shift were capped
 * small, but once they were widened to span nearly the full Unicode range (v3/v4), the
 * true intermediate value could go negative by more than a single UNICODE_MAX, so the
 * `+ UNICODE_MAX` correction wasn't enough and the computation silently wrapped around
 * 2^32 instead of around UNICODE_MAX, corrupting roughly half of all round trips
 * depending on key/nonce. Both functions now do the arithmetic in 64-bit.
 *
 * IMPORTANT: this is still an obfuscation layer, not authenticated encryption. It has
 * no MAC of its own and relies on being wrapped by the AEAD + X25519 layers elsewhere
 * in the pipeline for actual confidentiality/integrity.
 */

#pragma once

#include <sodium.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>
#include <algorithm>

/** @brief Maximum Unicode code point (exclusive upper bound used for modular arithmetic). */
static const uint32_t UNICODE_MAX = 0x110000;

/**
 * @class DeterministicRng
 * @brief SplitMix64 PRNG. Fully specified so it can be reimplemented identically outside Qt.
 *        NOT cryptographically secure -- only used to derive obfuscation parameters, never
 *        used anywhere a real secret (like the nonce) needs to be generated; that still goes
 *        through libsodium's randombytes_buf.
 */
class DeterministicRng {
public:
    explicit DeterministicRng(uint32_t seed) : state(seed) {}

    uint64_t next() {
        state += 0x9E3779B97F4A7C15ULL;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    /** @brief Returns a value in [lo, hi). */
    int bounded(int lo, int hi) {
        return lo + static_cast<int>(next() % static_cast<uint64_t>(hi - lo));
    }

    /** @brief Returns a value in [0, hi). */
    uint32_t bounded(uint32_t hi) {
        return static_cast<uint32_t>(next() % hi);
    }

private:
    uint64_t state;
};

/**
 * @class NCCrypt
 * @brief Handles multi-layer obfuscation and de-obfuscation of UTF-8 std::string messages.
 *
 * NCCrypt applies three layers of transformation, all keyed from a shared 32-bit key:
 * 1. Simple reversible scrambling
 * 2. Enigma-like rotor transform with per-message nonce header
 * 3. Caesar cipher Unicode shift derived from key
 *
 * The key must be shared between sender and receiver out-of-band (e.g. server-issued
 * channel key, never transmitted alongside the ciphertext).
 *
 * Wire-compatible with the QString version given the same 32-bit key -- both use the
 * same DeterministicRng, the same rotor math over the same sequence of Unicode code
 * points, and the same 8-hex-char nonce header format.
 */
class NCCrypt {
public:
    /**
     * Constructs an NCCrypt instance with a shared key.
     * @param key 32-bit shared secret. Both sender and receiver must use same key. Defaults to 0 (no key = insecure)
     */
    explicit NCCrypt(uint32_t key = 0) : rotorKey(key) {
        if (sodium_init() < 0)
            throw std::runtime_error("libsodium init failed");
    }

    /**
     * @brief Encrypts a message using all three layers.
     * @param msg Plaintext message (UTF-8).
     * @return Encrypted ciphertext as UTF-8 std::string.
     */
    std::string msgEncrypt(const std::string& msg) {
        int shift = caesarShiftFromKey();
        std::vector<char32_t> out = utf8Decode(msg);
        out = scramble(out);
        std::string enigma = enigmaEncrypt(out);
        // enigmaEncrypt returns header (ASCII hex) + UTF-8 body already; shift only the body.
        return applyCaesarToHeaderedString(enigma, shift);
    }

    /**
     * @brief Decrypts a message using all three layers in reverse.
     * @param msg Ciphertext message (UTF-8).
     * @return Decrypted plaintext as UTF-8 std::string.
     */
    std::string msgDecrypt(const std::string& msg) {
        int shift = caesarShiftFromKey();
        std::string unshifted = applyCaesarToHeaderedString(msg, -shift);
        std::vector<char32_t> out = enigmaDecrypt(unshifted);
        out = unscramble(out);
        return utf8Encode(out);
    }

private:
    uint32_t rotorKey;

    // -------------------------------------------------------------------------
    // UTF-8 <-> code point helpers
    // -------------------------------------------------------------------------

    static std::vector<char32_t> utf8Decode(const std::string &input) {
        std::vector<char32_t> out;
        out.reserve(input.size());
        size_t i = 0;
        const size_t n = input.size();
        while (i < n) {
            unsigned char b0 = static_cast<unsigned char>(input[i]);
            char32_t cp;
            size_t len;
            if ((b0 & 0x80) == 0x00) { cp = b0; len = 1; }
            else if ((b0 & 0xE0) == 0xC0) { cp = b0 & 0x1F; len = 2; }
            else if ((b0 & 0xF0) == 0xE0) { cp = b0 & 0x0F; len = 3; }
            else if ((b0 & 0xF8) == 0xF0) { cp = b0 & 0x07; len = 4; }
            else { throw std::runtime_error("Invalid UTF-8 lead byte"); }

            if (i + len > n)
                throw std::runtime_error("Truncated UTF-8 sequence");

            for (size_t k = 1; k < len; ++k) {
                unsigned char bk = static_cast<unsigned char>(input[i + k]);
                if ((bk & 0xC0) != 0x80)
                    throw std::runtime_error("Invalid UTF-8 continuation byte");
                cp = (cp << 6) | (bk & 0x3F);
            }

            out.push_back(cp);
            i += len;
        }
        return out;
    }

    static std::string utf8Encode(const std::vector<char32_t> &input) {
        std::string out;
        out.reserve(input.size() * 2);
        for (char32_t cp : input) {
            if (cp <= 0x7F) {
                out.push_back(static_cast<char>(cp));
            } else if (cp <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0xFFFF) {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // Layer 1: Scramble — key-independent, symmetric (operates on code points)
    // -------------------------------------------------------------------------

    static std::vector<char32_t> scramble(std::vector<char32_t> input) {
        for (size_t i = 0; i + 1 < input.size(); i += 2)
            std::swap(input[i], input[i + 1]);
        return input;
    }

    static std::vector<char32_t> unscramble(const std::vector<char32_t> &input) {
        // Same as scramble (swapping twice restores)
        return scramble(input);
    }

    // -------------------------------------------------------------------------
    // Layer 2: Enigma-style rotor transform — fully keyed
    // -------------------------------------------------------------------------

    struct Rotor {
        int offset;
        int notch;
        int step;   // how far position jumps per activation
        uint32_t position;
    };

    /**
     * @brief Creates a rotor whose offset, notch, and step are derived from key ^ seed.
     * @param seed  Per-rotor constant (1, 2, or 3).
     * @param position Initial rotor position derived from key ^ nonce.
     * @return Configured Rotor.
     */
    Rotor makeRotor(int seed, uint32_t position) const {
        DeterministicRng rng(static_cast<uint32_t>(seed) ^ rotorKey);
        Rotor r;
        r.offset = rng.bounded(1, static_cast<int>(UNICODE_MAX));
        r.notch  = rng.bounded(500, 3000);
        r.step   = rng.bounded(1, static_cast<int>(UNICODE_MAX));
        r.position = position;
        return r;
    }

    void stepRotors(Rotor &r1, Rotor &r2, Rotor &r3) const {
        r3.position = (r3.position + static_cast<uint32_t>(r3.step)) % UNICODE_MAX;
        if (r3.position % static_cast<uint32_t>(r3.notch) == 0)
            r2.position = (r2.position + static_cast<uint32_t>(r2.step)) % UNICODE_MAX;
        if (r2.position % static_cast<uint32_t>(r2.notch) == 0)
            r1.position = (r1.position + static_cast<uint32_t>(r1.step)) % UNICODE_MAX;
    }

    inline uint64_t reflect(uint64_t v) const {
        return static_cast<uint64_t>(UNICODE_MAX) - 1 - v;
    }

    std::vector<char32_t> enigmaProcess(const std::vector<char32_t> &input, uint32_t p1, uint32_t p2, uint32_t p3) const {
        Rotor r1 = makeRotor(1, p1);
        Rotor r2 = makeRotor(2, p2);
        Rotor r3 = makeRotor(3, p3);

        std::vector<char32_t> out;
        out.reserve(input.size());

        for (char32_t code32 : input) {
            stepRotors(r1, r2, r3);

            // NOTE: uses uint64_t throughout, not uint32_t. Now that offset/position can
            // be as large as UNICODE_MAX-1, doing this in 32-bit arithmetic can wrap
            // around 2^32 before the final "% UNICODE_MAX" is applied, which silently
            // corrupts the result (this was a real bug -- see file header notes).
            uint64_t c = code32;
            c = (c + static_cast<uint64_t>(r3.offset) + r3.position) % UNICODE_MAX;
            c = (c + static_cast<uint64_t>(r2.offset) + r2.position) % UNICODE_MAX;
            c = (c + static_cast<uint64_t>(r1.offset) + r1.position) % UNICODE_MAX;

            c = reflect(c);

            c = (c + UNICODE_MAX - (static_cast<uint64_t>(r1.offset) + r1.position) % UNICODE_MAX) % UNICODE_MAX;
            c = (c + UNICODE_MAX - (static_cast<uint64_t>(r2.offset) + r2.position) % UNICODE_MAX) % UNICODE_MAX;
            c = (c + UNICODE_MAX - (static_cast<uint64_t>(r3.offset) + r3.position) % UNICODE_MAX) % UNICODE_MAX;

            out.push_back(static_cast<char32_t>(c));
        }
        return out;
    }

    /** @return 8-hex-char nonce header followed by the UTF-8 encoded enigma body. */
    std::string enigmaEncrypt(const std::vector<char32_t>& plainText) const {
        uint32_t nonce;
        randombytes_buf(&nonce, sizeof(nonce));

        DeterministicRng posRng(rotorKey ^ nonce);
        uint32_t p1 = posRng.bounded(UNICODE_MAX);
        uint32_t p2 = posRng.bounded(UNICODE_MAX);
        uint32_t p3 = posRng.bounded(UNICODE_MAX);

        char headerBuf[9];
        std::snprintf(headerBuf, sizeof(headerBuf), "%08X", nonce);

        std::vector<char32_t> body = enigmaProcess(plainText, p1, p2, p3);
        return std::string(headerBuf) + utf8Encode(body);
    }

    /** @param ciphertext Full ciphertext including the 8-char hex nonce header. */
    std::vector<char32_t> enigmaDecrypt(const std::string& ciphertext) const {
        if (ciphertext.size() < 8)
            throw std::runtime_error("Invalid ciphertext");

        std::string headerStr = ciphertext.substr(0, 8);
        char *endPtr = nullptr;
        unsigned long parsed = std::strtoul(headerStr.c_str(), &endPtr, 16);
        if (endPtr != headerStr.c_str() + headerStr.size())
            throw std::runtime_error("Invalid header");
        uint32_t nonce = static_cast<uint32_t>(parsed);

        DeterministicRng posRng(rotorKey ^ nonce);
        uint32_t p1 = posRng.bounded(UNICODE_MAX);
        uint32_t p2 = posRng.bounded(UNICODE_MAX);
        uint32_t p3 = posRng.bounded(UNICODE_MAX);

        std::vector<char32_t> body = utf8Decode(ciphertext.substr(8));
        return enigmaProcess(body, p1, p2, p3);
    }

    // --- Layer 3: Caesar cipher shift ---
    int caesarShiftFromKey() const {
        uint32_t shift = (rotorKey ^ 0x9E3779B9u) % UNICODE_MAX;
        return (shift == 0) ? 1 : static_cast<int>(shift);
    }

    std::vector<char32_t> caesarShift(const std::vector<char32_t> &input, int shift) const {
        std::vector<char32_t> out;
        out.reserve(input.size());

        for (char32_t code32 : input) {
            // NOTE: int64_t, not int/uint32_t -- shift can now be up to UNICODE_MAX-1 in
            // magnitude (either sign), which overflowed 32-bit arithmetic here (see file
            // header notes).
            int64_t c = (static_cast<int64_t>(code32) + shift) % static_cast<int64_t>(UNICODE_MAX);
            if (c < 0) c += UNICODE_MAX;
            out.push_back(static_cast<char32_t>(c));
        }

        return out;
    }

    /**
     * @brief Applies the Caesar layer to the body of an already-headered (8 hex char
     *        nonce prefix) string, leaving the header untouched, and returns the
     *        result re-headered the same way. Used because Caesar is layered outside
     *        the enigma header in both msgEncrypt/msgDecrypt.
     */
    std::string applyCaesarToHeaderedString(const std::string &headered, int shift) const {
        if (headered.size() < 8)
            throw std::runtime_error("Invalid ciphertext");
        std::string header = headered.substr(0, 8);
        std::vector<char32_t> body = utf8Decode(headered.substr(8));
        body = caesarShift(body, shift);
        return header + utf8Encode(body);
    }
};