/**
 * @file Bip39.h
 * @brief BIP39 mnemonic phrase generation and seed-to-keypair derivation.
 * @author SashexSRB
 *
 * Provides:
 * - 10-word phrase generation via libsodium CSPRNG
 * - Deterministic Ed25519 keypair derivation from a phrase:
 *     phrase → Argon2id (salt = username) → 32-byte root key
 *           → crypto_sign_seed_keypair → Ed25519 keypair
 *
 * The private key never leaves the device. The server stores only the
 * public key and uses it to verify signed challenges during account recovery.
 *
 * The 2048-word English wordlist lives in Bip39.cpp, not here: as a
 * namespace-scope `static constexpr` in a header, every translation unit that
 * included this file got its own copy of it.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace synapsys::crypto {

/**
 * @brief Generates a cryptographically random 10-word BIP39 mnemonic phrase.
 *
 * Not checksummed, but carries roughly 110 bits of entropy.
 *
 * @return QStringList of 10 words.
 * @throws std::runtime_error if libsodium fails to initialise.
 */
QStringList generateMnemonic();

    /**
     * @brief Derives the recovery keypair from a phrase and an explicit salt.
     *
     * The salt is chosen at registration and stored by the server, so it does
     * not move when the username does. The phrase is read as
     * normalizedMnemonic() reads it.
     *
     * @param words The mnemonic.
     * @param salt Exactly crypto_pwhash_SALTBYTES bytes.
     * @param pubKeyOut Receives the Ed25519 public key.
     * @param privKeyOut Receives the Ed25519 secret key.
     * @throws std::runtime_error on a wrong-sized salt or a derivation failure.
     */
    void deriveKeypairFromMnemonic(
        const QStringList& words,
        const QByteArray& salt,
        QByteArray& pubKeyOut,
        QByteArray& privKeyOut
    );

/**
 * @brief Signs a recovery challenge with a phrase-derived private key.
 * @param challenge What to sign: synapsys::auth::recoveryMessage() over the
 *        challenge the server issued.
 * @param privKey The 64-byte Ed25519 private key.
 * @return 64-byte detached Ed25519 signature.
 * @throws std::runtime_error if the key size is wrong or signing fails.
 */
QByteArray signChallenge(const QByteArray& challenge, const QByteArray& privKey);

/**
 * @brief Checks that a phrase is usable before deriving anything from it.
 *
 * Reads the phrase as normalizedMnemonic() does, as derivation does too.
 *
 * @param words The phrase to check.
 * @return true if all words are valid BIP39 words and the count is exactly 10.
 */
bool validateMnemonic(const QStringList& words);

/**
 * @brief A phrase however it was typed, in the one form it is derived from.
 *
 * Every word trimmed and in lower case, and one word per entry, however the
 * spaces fell: the phrase checked and the phrase derived are the same one.
 *
 * @param words The phrase as typed.
 * @return The words.
 */
QStringList normalizedMnemonic(const QStringList& words);

/** @brief How many words the BIP39 English list has: 2048. */
constexpr int kBip39WordCount = 2048;

/**
 * @brief One word of the BIP39 English list, which is sorted.
 * @param index 0..kBip39WordCount-1.
 * @return The word, or an empty string for an index out of range.
 */
QString bip39Word(int index);

/**
 * @brief Where a word is on the BIP39 English list.
 * @param word The word, exactly (lower case, no spaces).
 * @return Its index, or -1 when it is not on the list.
 */
int bip39Index(const QString& word);

} // namespace synapsys::crypto