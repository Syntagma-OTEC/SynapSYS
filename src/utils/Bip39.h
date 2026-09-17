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
 * The 2048-word English wordlist lives in Bip39.cpp, not here. As a
 * namespace-scope `static constexpr` in a header it had internal linkage, so
 * every translation unit that included this file got its own complete copy of
 * 2048 pointers plus the string data — and nothing outside the two functions
 * that consult it ever needed to see it.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace synapsys::crypto {

/**
 * @brief Generates a cryptographically random 10-word BIP39 mnemonic phrase.
 *
 * The result is not checksummed (pure random selection) but provides ~110
 * bits of entropy across 10 words, which is sufficient for account recovery.
 *
 * @return QStringList of 10 words.
 * @throws std::runtime_error if libsodium fails to initialise.
 */
QStringList generateMnemonic();

/**
 * @brief Derives a deterministic Ed25519 keypair from a mnemonic phrase and username.
 *
 * Derivation chain:
 *   phrase (words joined by spaces) + username as salt
 *     → Argon2id → 32-byte root key (crypto_sign seed)
 *     → crypto_sign_seed_keypair → Ed25519 keypair
 *
 * The private key never leaves the device. Only the public key is sent to
 * the server during registration.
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
 * @brief Signs a recovery challenge with a phrase-derived private key.
 * @return 64-byte detached Ed25519 signature.
 * @throws std::runtime_error if the key size is wrong or signing fails.
 */
QByteArray signChallenge(const QByteArray& challenge, const QByteArray& privKey);

/**
 * @brief Validates a mnemonic phrase — checks all words exist in the BIP39 wordlist.
 * @return true if all words are valid BIP39 words and the count is exactly 10.
 */
bool validateMnemonic(const QStringList& words);

} // namespace synapsys::crypto