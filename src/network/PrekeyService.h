/**
 * @file PrekeyService.h
 * @brief This account's signed prekey and one-time prekey pool, sealed on disk.
 * @author SashexSRB
 *
 * The signed prekey rotates on a 7-day cycle, with the previous one kept for a
 * grace period so a handshake built against it still completes. One-time
 * prekeys are generated in batches and consumed one per incoming handshake.
 *
 * Sealed with Argon2id + secretbox under the account password, same as
 * DmIdentityService.
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace synapsys::network {
    class PrekeyService {
    public:
        struct SignedPrekey {
            qint64 keyId = 0;
            QByteArray publicKey;
            QByteArray privateKey;
            QByteArray signature;
            qint64 createdAtMs = 0;
        };

        struct OneTimePrekey {
            qint64 keyId = 0;
            QByteArray publicKey;
            QByteArray privateKey;
        };

        struct PrekeyBundle {
            SignedPrekey currentSpk;
            SignedPrekey previousSpk;
            QVector<OneTimePrekey> oneTimePrekeys;
        };

        static constexpr int kOpkBatchSize = 100;
        static constexpr qint64 kSpkRotationMs = 7LL * 24 * 60 * 60 * 1000; // 7 days
        static constexpr qint64 kSpkGraceMs    = 7LL * 24 * 60 * 60 * 1000; // 7 days

        /** @brief Generates a new signed prekey, signed by the account's Ed25519 identity. */
        static SignedPrekey generateSignedPrekey(const QByteArray& identitySignPrivateKey);

        /** @brief Generates @p count one-time prekeys with strictly increasing key ids. */
        static QVector<OneTimePrekey> generateOneTimePrekeys(int count = kOpkBatchSize);

        /** @brief True if this account already has a prekey store on this device. */
        static bool exists(const QString& accountId);

        /**
         * @brief Unseals the stored bundle.
         * @throws std::runtime_error if absent, if @p password is wrong, or if the file is corrupt.
         */
        static PrekeyBundle load(const QString& accountId, const QString& password);

        /** @brief Seals and writes the whole bundle, replacing any previous file. */
        static void store(const QString& accountId, const QString& password, const PrekeyBundle& bundle);

        // Removes a consumed OPK from local storage once an incoming handshake
        // has successfully used it. Caller re-persists via store() afterward.
        static void consumeOneTimePrekey(PrekeyBundle& bundle, qint64 keyId);

        /** @brief True once the current signed prekey is older than the rotation period. */
        static bool needsRotation(const SignedPrekey& current);

    private:
        static QString pathFor(const QString& accountId);
        static QByteArray deriveKey(const QString& password, const QByteArray& salt);

        /**
         * @brief Reserves a block of @p count strictly increasing key ids.
         *
         * Seeded from the wall clock so ids stay unique across restarts, but
         * never re-issues an id already handed out in this process: a
         * replenish batch generated less than @p count ms after the previous
         * one would otherwise overlap it, and the server's (user_id, key_id)
         * primary key would silently INSERT IGNORE the duplicates away.
         */
        static qint64 reserveKeyIdBlock(int count);

        static QJsonObject spkToJson(const SignedPrekey& spk);
        static SignedPrekey spkFromJson(const QJsonObject& o);
        static QJsonObject opkToJson(const OneTimePrekey& opk);
        static OneTimePrekey opkFromJson(const QJsonObject& o);
    };
}
