/**
 * @file NCCrypt.h
 * @brief Multi-layer Unicode text obfuscation (NOT a security boundary on its own).
 * @author SashexSRB
 *
 * All operations are reversible and support full Unicode text, expressed as UTF-8
 * encoded std::string. Rotor seeds, positions, steps, and Caesar shift are all derived
 * from a shared key AND the per-message nonce (see v6 notes below). The per-message
 * nonce is generated using libsodium's CSPRNG.
 *
 * v7 (masked header): previously the 32-bit nonce was written as 8 literal ASCII
 * hex characters ("689556D8...") at the front of every ciphertext -- trivially
 * recognizable as a fixed-width nonce field on sight, independent of whether the rest
 * of the algorithm was known. The nonce is now masked with a key-only keystream
 * (DeterministicRng seeded `rotorKey ^ HEADER_DOMAIN`, split into two 16-bit halves,
 * each added mod 0x10000 with its mask) and emitted as two ordinary code points at
 * the front of the SAME utf8Encode() call that produces the rest of the ciphertext --
 * there's no separate ASCII field left at all, and the whole message is decoded as one
 * vector<char32_t> on the receiving side. Necessarily key-only (the nonce isn't known
 * yet when this mask is derived, so there's nothing else to key it on) -- this hides
 * the nonce from casual/structural inspection but, like any key-only derivation, a
 * full reverse-engineer of the algorithm plus the key still recovers it. It is not a
 * substitute for the nonce being allowed to be public in the first place; it just
 * stops it from looking like one. NOT wire-compatible with v6 or earlier (no more
 * fixed-width 8-char header).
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
 * @brief U+D800-U+DFFF (the UTF-16 surrogate block) are not valid standalone
 *        Unicode scalar values and cannot legally appear in UTF-8 or a
 *        QString. NCCrypt's own utf8Encode/Decode are permissive and will
 *        round-trip them bit-for-bit, but ciphertext also passes through
 *        Qt's strict UTF-8 decoder (QString::fromStdString, JSON encoding)
 *        elsewhere in the pipeline, which silently replaces any such
 *        sequence with U+FFFD -- corrupting the ciphertext before it's even
 *        sent. All cipher arithmetic below therefore operates on a "dense"
 *        index space with this hole removed, via toDenseIndex/fromDenseIndex,
 *        so no operation can ever emit a lone surrogate.
 */
static const uint32_t SURROGATE_LO = 0xD800u;
static const uint32_t SURROGATE_SPAN = 0x800u; // D800..DFFF inclusive = 2048 values

/** @brief Valid (non-surrogate) code points across the full Unicode range. */
static const uint32_t VALID_RANGE = UNICODE_MAX - SURROGATE_SPAN;

/** @brief Valid (non-surrogate) code points within the 16-bit BMP, used for the header mask. */
static const uint32_t BMP_VALID_RANGE = 0x10000u - SURROGATE_SPAN;

/** @brief Maps a valid Unicode scalar value to a dense index with the surrogate hole removed. */
static inline uint32_t toDenseIndex(uint32_t cp) {
    return (cp < SURROGATE_LO) ? cp : (cp - SURROGATE_SPAN);
}

/** @brief Inverse of toDenseIndex: maps a dense index back to a valid Unicode scalar value. */
static inline uint32_t fromDenseIndex(uint32_t idx) {
    return (idx < SURROGATE_LO) ? idx : (idx + SURROGATE_SPAN);
}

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
 * NCCrypt applies three layers of transformation, keyed from a shared 32-bit key AND
 * a fresh per-message nonce:
 * 1. Simple reversible scrambling (key-independent)
 * 2. Enigma-like rotor transform, rotor start positions derived from key ^ nonce
 * 3. Caesar cipher Unicode shift, ALSO derived from key ^ nonce (v6)
 *
 * The key must be shared between sender and receiver out-of-band (e.g. server-issued
 * channel key, never transmitted alongside the ciphertext).
 *
 * NOT wire-compatible with the v5/QString version -- the Caesar shift is now nonce
 * dependent instead of being a fixed function of the key alone.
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
     * @return Encrypted ciphertext as UTF-8 std::string. The nonce is masked and
     *         carried as the first two code points, not a separate ASCII field.
     */
    std::string msgEncrypt(const std::string& msg) {
        uint32_t nonce;
        randombytes_buf(&nonce, sizeof(nonce));
        MsgParams mp = deriveParams(nonce);
        HeaderMask hm = deriveHeaderMask();

        // Split the 32-bit nonce into two halves sized for VALID_RANGE (not
        // 0x10000/16-bit halves as before) - VALID_RANGE has enough capacity
        // per code point (~20.1 bits) that two of them still losslessly cover
        // the full 32-bit nonce space, while guaranteeing every code point we
        // emit stays outside the surrogate hole.
        uint32_t hiRaw = nonce / VALID_RANGE;
        uint32_t loRaw = nonce % VALID_RANGE;
        uint32_t encHi = (hiRaw + hm.maskHi) % VALID_RANGE;
        uint32_t encLo = (loRaw + hm.maskLo) % VALID_RANGE;

        std::vector<char32_t> cps;
        cps.push_back(static_cast<char32_t>(fromDenseIndex(encHi)));
        cps.push_back(static_cast<char32_t>(fromDenseIndex(encLo)));

        std::vector<char32_t> body = utf8Decode(msg);
        body = scramble(body);
        body = enigmaProcess(body, mp.p1, mp.p2, mp.p3);
        body = caesarShift(body, mp.shift);
        cps.insert(cps.end(), body.begin(), body.end());

        return utf8Encode(cps);
    }

    /**
     * @brief Decrypts a message using all three layers in reverse.
     * @param msg Ciphertext message (UTF-8), masked nonce as first two code points.
     * @return Decrypted plaintext as UTF-8 std::string.
     */
    std::string msgDecrypt(const std::string& msg) {
        std::vector<char32_t> all = utf8Decode(msg);
        if (all.size() < 2)
            throw std::runtime_error("Invalid ciphertext");

        HeaderMask hm = deriveHeaderMask();
        uint32_t encHi = toDenseIndex(static_cast<uint32_t>(all[0]));
        uint32_t encLo = toDenseIndex(static_cast<uint32_t>(all[1]));
        uint32_t hiRaw = (encHi + VALID_RANGE - hm.maskHi) % VALID_RANGE;
        uint32_t loRaw = (encLo + VALID_RANGE - hm.maskLo) % VALID_RANGE;
        uint32_t nonce = static_cast<uint32_t>(
            static_cast<uint64_t>(hiRaw) * VALID_RANGE + loRaw
        );

        MsgParams mp = deriveParams(nonce);

        std::vector<char32_t> body(all.begin() + 2, all.end());
        body = caesarShift(body, -mp.shift);
        body = enigmaProcess(body, mp.p1, mp.p2, mp.p3);
        body = unscramble(body);
        return utf8Encode(body);
    }

private:
    uint32_t rotorKey;

    /** @brief Per-message parameters, all derived from a single rotorKey^nonce seed. */
    struct MsgParams {
        uint32_t p1, p2, p3; // rotor start positions
        int shift;           // Caesar shift
    };

    /**
     * @brief Fixed domain-separation constant for the header mask stream, so it can
     *        never collide with the rotor-seed streams (which are keyed 1/2/3) or the
     *        per-message stream (keyed rotorKey ^ nonce).
     */
    static const uint32_t HEADER_DOMAIN = 0xA53C9F17u;

    /** @brief Two 16-bit masks used to hide the nonce itself in the ciphertext header. */
    struct HeaderMask {
        uint32_t maskHi, maskLo;
    };

    /**
     * @brief Derives the header mask from the channel key ALONE (rotorKey ^
     *        HEADER_DOMAIN) -- necessarily key-only, since the nonce isn't known yet
     *        when the receiver needs to unmask it. This hides the nonce from casual
     *        inspection (it no longer looks like an 8-char ASCII hex field) but does
     *        not add per-message unpredictability to the mask itself; that's an
     *        unavoidable property of masking the one value everything else is keyed
     *        on.
     */
    HeaderMask deriveHeaderMask() const {
        DeterministicRng hdrRng(rotorKey ^ HEADER_DOMAIN);
        HeaderMask hm;
        hm.maskHi = hdrRng.bounded(VALID_RANGE);
        hm.maskLo = hdrRng.bounded(VALID_RANGE);
        return hm;
    }

    /**
     * @brief Derives every per-message parameter (rotor positions + Caesar shift) from
     *        one DeterministicRng stream seeded with rotorKey ^ nonce. Drawing the
     *        shift from the SAME stream (right after p1/p2/p3) means there's no extra
     *        static, key-only computation left anywhere in the pipeline for an
     *        attacker to precompute once and reuse.
     *
     *        Drawn from VALID_RANGE, not UNICODE_MAX, to match the dense
     *        (surrogate-hole-removed) domain that enigmaProcess/caesarShift
     *        now operate in - see toDenseIndex/fromDenseIndex.
     */
    MsgParams deriveParams(uint32_t nonce) const {
        DeterministicRng posRng(rotorKey ^ nonce);
        MsgParams mp;
        mp.p1 = posRng.bounded(VALID_RANGE);
        mp.p2 = posRng.bounded(VALID_RANGE);
        mp.p3 = posRng.bounded(VALID_RANGE);

        uint32_t shiftSeed = posRng.bounded(VALID_RANGE);
        uint32_t s = (shiftSeed ^ 0x9E3779B9u) % VALID_RANGE;
        mp.shift = (s == 0) ? 1 : static_cast<int>(s);
        return mp;
    }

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
        r.offset = rng.bounded(1, static_cast<int>(VALID_RANGE));
        r.notch  = rng.bounded(500, 3000);
        r.step   = rng.bounded(1, static_cast<int>(VALID_RANGE));
        r.position = position;
        return r;
    }

    void stepRotors(Rotor &r1, Rotor &r2, Rotor &r3) const {
        r3.position = (r3.position + static_cast<uint32_t>(r3.step)) % VALID_RANGE;
        if (r3.position % static_cast<uint32_t>(r3.notch) == 0)
            r2.position = (r2.position + static_cast<uint32_t>(r2.step)) % VALID_RANGE;
        if (r2.position % static_cast<uint32_t>(r2.notch) == 0)
            r1.position = (r1.position + static_cast<uint32_t>(r1.step)) % VALID_RANGE;
    }

    inline uint64_t reflect(uint64_t v) const {
        return static_cast<uint64_t>(VALID_RANGE) - 1 - v;
    }

    /**
     * @brief Self-inverse rotor transform (Enigma-style reflector), given the same
     *        p1/p2/p3 start positions it will decrypt whatever it encrypted.
     *
     *        Operates in the dense (surrogate-hole-removed) index space: every
     *        input code point is mapped via toDenseIndex before the modular
     *        arithmetic (mod VALID_RANGE, not UNICODE_MAX) and mapped back via
     *        fromDenseIndex before being returned, so the output can never be
     *        a lone surrogate.
     */
    std::vector<char32_t> enigmaProcess(const std::vector<char32_t> &input, uint32_t p1, uint32_t p2, uint32_t p3) const {
        Rotor r1 = makeRotor(1, p1);
        Rotor r2 = makeRotor(2, p2);
        Rotor r3 = makeRotor(3, p3);

        std::vector<char32_t> out;
        out.reserve(input.size());

        for (char32_t code32 : input) {
            stepRotors(r1, r2, r3);

            uint64_t c = toDenseIndex(static_cast<uint32_t>(code32));
            c = (c + static_cast<uint64_t>(r3.offset) + r3.position) % VALID_RANGE;
            c = (c + static_cast<uint64_t>(r2.offset) + r2.position) % VALID_RANGE;
            c = (c + static_cast<uint64_t>(r1.offset) + r1.position) % VALID_RANGE;

            c = reflect(c);

            c = (c + VALID_RANGE - (static_cast<uint64_t>(r1.offset) + r1.position) % VALID_RANGE) % VALID_RANGE;
            c = (c + VALID_RANGE - (static_cast<uint64_t>(r2.offset) + r2.position) % VALID_RANGE) % VALID_RANGE;
            c = (c + VALID_RANGE - (static_cast<uint64_t>(r3.offset) + r3.position) % VALID_RANGE) % VALID_RANGE;

            out.push_back(static_cast<char32_t>(fromDenseIndex(static_cast<uint32_t>(c))));
        }
        return out;
    }

    // --- Layer 3: Caesar cipher shift ---

    /**
     * @brief Same dense-index mapping as enigmaProcess (see above) - shifts within
     *        VALID_RANGE and maps back through fromDenseIndex, so the output can
     *        never land in the surrogate hole either.
     */
    std::vector<char32_t> caesarShift(const std::vector<char32_t> &input, int shift) const {
        std::vector<char32_t> out;
        out.reserve(input.size());

        for (char32_t code32 : input) {
            int64_t dense = static_cast<int64_t>(toDenseIndex(static_cast<uint32_t>(code32)));
            int64_t c = (dense + shift) % static_cast<int64_t>(VALID_RANGE);
            if (c < 0) c += VALID_RANGE;
            out.push_back(static_cast<char32_t>(fromDenseIndex(static_cast<uint32_t>(c))));
        }

        return out;
    }
};