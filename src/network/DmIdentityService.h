/**
* @file DmIdentityService.h
 * @brief The account's long-lived DM identity keypairs, sealed on disk.
 * @author SashexSRB
 *
 * Two keypairs per account: an X25519 pair for Diffie-Hellman and an Ed25519
 * pair for signing prekeys. The public halves are stored in the clear so they
 * can be re-uploaded without unsealing; the private halves are sealed together
 * as `dhPrivateKey || signPrivateKey` under an Argon2id-stretched password.
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::network {

    class DmIdentityService {
    public:
        struct Identity {
            QByteArray dhPublicKey;
            QByteArray dhPrivateKey;
            QByteArray signPublicKey;
            QByteArray signPrivateKey;
        };

        /**
         * @brief Unseals this account's stored identity.
         * @throws std::runtime_error if absent, if @p password is wrong, or if the file is corrupt.
         */
        static Identity load(const QString& accountId, const QString& password);

        /** @brief True if this account already has a stored identity on this device. */
        static bool exists(const QString& accountId);

        /**
         * @brief Generates a fresh identity and seals it to disk.
         *
         * Overwrites any existing file, which would orphan every session key
         * already agreed under the old identity - callers check exists() first.
         */
        static Identity generateAndStore(const QString& accountId, const QString& password);

    private:
        static QString pathFor(const QString& accountId);
        static QByteArray deriveKey(const QString& password, const QByteArray& salt);
    };

}
