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
 * @brief Derives a deterministic Ed25519 keypair from a mnemonic phrase and username.
 *
 * The private key never leaves the device. Only the public key is sent to the
 * server during registration.
 *
 * @param words      The 10-word mnemonic phrase.
 * @param username   The account username, used as Argon2 salt.
 * @param pubKeyOut  Output: 32-byte Ed25519 public key.
 * @param privKeyOut Output: 64-byte Ed25519 private key (seed + pubkey).
 * @throws std::runtime_error if derivation fails.
 */
void deriveKeypairFromMnemonic(
        const QStringList& words,
        const QString& username,
        QByteArray& pubKeyOut,
        QByteArray& privKeyOut
    );

    /**
     * @brief Derives the recovery keypair from a phrase and an explicit salt.
     *
     * The salt is chosen at registration and stored by the server, so it does
     * not move when the username does.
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
     * @brief The salt accounts registered before explicit salts were derived with.
     * @param username The username at registration.
     * @return Its UTF-8 bytes, cut or zero-padded to the salt length.
     */
    QByteArray legacyRecoverySalt(const QString& username);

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
 * @param words The phrase to check.
 * @return true if all words are valid BIP39 words and the count is exactly 10.
 */
bool validateMnemonic(const QStringList& words);

} // namespace synapsys::crypto