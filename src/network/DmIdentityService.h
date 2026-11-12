/**
 * @file DmIdentityService.h
 * @brief The account's long-lived DM identity keypairs, sealed on disk.
 * @author SashexSRB
 *
 * Two keypairs per account: an X25519 pair for Diffie-Hellman and an Ed25519
 * pair for signing prekeys. The public halves are stored in the clear so they
 * can be re-uploaded without unsealing; the private halves are sealed together
 * as `dhPrivateKey || signPrivateKey` under the account's master key.
 *
 * The master key comes from LocalVault, not from the password. See
 * LocalVault.h for why.
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::network {

    /**
     * @class DmIdentityService
     * @brief Generates, seals and reopens one account's DM identity.
     */
    class DmIdentityService {
    public:
        /**
         * @struct Identity
         * @brief Both identity keypairs of one account.
         */
        struct Identity {
            QByteArray dhPublicKey;    ///< X25519 public half, uploaded to the server.
            QByteArray dhPrivateKey;   ///< X25519 private half, never leaves the device.
            QByteArray signPublicKey;  ///< Ed25519 public half, uploaded to the server.
            QByteArray signPrivateKey; ///< Ed25519 private half, signs this account's prekeys.
        };

        /**
         * @brief Unseals this account's stored identity.
         * @param accountId The account whose identity to open.
         * @param masterKey This account's master key, from LocalVault::unlock().
         * @return The identity, both halves of both keypairs.
         * @throws std::runtime_error if absent, if @p masterKey is wrong, or if the file is corrupt.
         */
        static Identity load(const QString& accountId, const QByteArray& masterKey);

        /**
         * @brief Whether this account already has a stored identity on this device.
         * @param accountId The account to check.
         * @return true if a file exists.
         */
        static bool exists(const QString& accountId);

        /**
         * @brief Generates a fresh identity and seals it to disk.
         *
         * Overwrites any existing file and orphans every session key agreed
         * under the old identity, so callers check exists() first.
         *
         * @param accountId The account to generate for.
         * @param masterKey This account's master key, from LocalVault::unlock().
         * @return The new identity.
         */
        static Identity generateAndStore(const QString& accountId, const QByteArray& masterKey);

        /**
         * @brief Deletes this account's stored identity, if any.
         *
         * For an identity a link brought that was not taken: the device is
         * linked afresh, and nothing later picks the file up.
         *
         * @param accountId The account.
         */
        static void remove(const QString& accountId);

    private:
        /**
         * @brief Where this account's identity file lives.
         * @param accountId The account to build a path for.
         * @return Absolute path to the sealed file.
         */
        static QString pathFor(const QString& accountId);
    };

}
