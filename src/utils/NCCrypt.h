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

/**
 * Implementation detail (the dense-index helpers, the SplitMix64 rotor PRNG,
 * and the Unicode range constants) lives in NCCrypt.cpp. None of it was ever
 * referenced outside that one translation unit, and as file-scope `static`
 * declarations in this header every includer got a private copy.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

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
    explicit NCCrypt(uint32_t key = 0);

    /**
     * @brief Encrypts a message using all three layers.
     * @param msg Plaintext message (UTF-8).
     * @return Encrypted ciphertext as UTF-8 std::string. The nonce is masked and
     *         carried as the first two code points, not a separate ASCII field.
     */
    std::string msgEncrypt(const std::string& msg);

    /**
     * @brief Decrypts a message using all three layers in reverse.
     * @param msg Ciphertext message (UTF-8), masked nonce as first two code points.
     * @return Decrypted plaintext as UTF-8 std::string.
     */
    std::string msgDecrypt(const std::string& msg);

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
    // constexpr rather than const: a constexpr static member is implicitly
    // inline in C++17, so it needs no out-of-line definition now that the
    // function using it lives in the .cpp.
    static constexpr uint32_t HEADER_DOMAIN = 0xA53C9F17u;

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
    HeaderMask deriveHeaderMask() const;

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
    MsgParams deriveParams(uint32_t nonce) const;

    // -------------------------------------------------------------------------
    // UTF-8 <-> code point helpers
    // -------------------------------------------------------------------------
    static std::vector<char32_t> utf8Decode(const std::string& input);
    static std::string           utf8Encode(const std::vector<char32_t>& input);

    // -------------------------------------------------------------------------
    // Layer 1: Scramble — key-independent, symmetric (operates on code points)
    // -------------------------------------------------------------------------
    static std::vector<char32_t> scramble(std::vector<char32_t> input);
    static std::vector<char32_t> unscramble(const std::vector<char32_t>& input);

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
    Rotor makeRotor(int seed, uint32_t position) const;

    void stepRotors(Rotor& r1, Rotor& r2, Rotor& r3) const;

    uint64_t reflect(uint64_t v) const;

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
    std::vector<char32_t> enigmaProcess(const std::vector<char32_t>& input,
                                         uint32_t p1, uint32_t p2, uint32_t p3) const;

    // --- Layer 3: Caesar cipher shift ---

    /**
     * @brief Same dense-index mapping as enigmaProcess (see above) - shifts within
     *        VALID_RANGE and maps back through fromDenseIndex, so the output can
     *        never land in the surrogate hole either.
     */
    std::vector<char32_t> caesarShift(const std::vector<char32_t>& input, int shift) const;
};
