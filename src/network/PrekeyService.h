/**
 * @file PrekeyService.h
 * @brief This account's signed prekey and one-time prekey pool, sealed on disk.
 * @author SashexSRB
 *
 * The signed prekey rotates on a 7-day cycle, with the previous one kept for a
 * grace period so a handshake built against it still completes. One-time
 * prekeys are generated in batches and consumed one per incoming handshake.
 *
 * Sealed with secretbox under the account's master key, same as
 * DmIdentityService.
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace synapsys::network {
    /**
     * @class PrekeyService
     * @brief Generates, stores and rotates the prekeys other users hand shake against.
     */
    class PrekeyService {
    public:
        /**
         * @struct SignedPrekey
         * @brief A medium-term prekey, signed by the account's identity.
         */
        struct SignedPrekey {
            qint64 keyId = 0;        ///< Identifies this prekey to the server and to peers.
            QByteArray publicKey;    ///< X25519 public half, published in the bundle.
            QByteArray privateKey;   ///< X25519 private half, never leaves the device.
            QByteArray signature;    ///< Ed25519 signature over signedPrekeyMessage().
            qint64 createdAtMs = 0;  ///< When it was generated, for rotation.

            /**
             * @brief The requests already answered under it, by the initiator's ephemeral key, as hex.
             *
             * Oldest first, at most kMaxAnsweredRequests. Goes with the prekey.
             */
            QStringList answered;
        };

        /**
         * @struct OneTimePrekey
         * @brief A prekey consumed by a single incoming handshake.
         */
        struct OneTimePrekey {
            qint64 keyId = 0;      ///< Identifies this prekey to the server and to peers.
            QByteArray publicKey;  ///< X25519 public half, published in the bundle.
            QByteArray privateKey; ///< X25519 private half, never leaves the device.
        };

        /**
         * @struct PrekeyBundle
         * @brief Everything this account keeps on disk about its own prekeys.
         */
        struct PrekeyBundle {
            SignedPrekey currentSpk;                ///< The signed prekey in use.
            SignedPrekey previousSpk;               ///< The one it replaced, still inside its grace period.
            QVector<OneTimePrekey> oneTimePrekeys;  ///< The unconsumed one-time prekeys.
        };

        /** @brief How many one-time prekeys are generated per batch. */
        static constexpr int kOpkBatchSize = 100;

        /** @brief Most answered requests remembered per signed prekey; the oldest is forgotten past it. */
        static constexpr int kMaxAnsweredRequests = 2000;

        /** @brief How long a signed prekey is used before a new one is generated. */
        static constexpr qint64 kSpkRotationMs = 7LL * 24 * 60 * 60 * 1000;

        /** @brief How long a replaced signed prekey still completes handshakes. */
        static constexpr qint64 kSpkGraceMs    = 7LL * 24 * 60 * 60 * 1000;

        /**
         * @brief Generates a new signed prekey for this device.
         * @param identitySignPrivateKey The account's Ed25519 private key, which signs it.
         * @param serverIdentityKey The pinned identity key of the server it is published on.
         * @param userId The account, as its decimal id.
         * @param deviceId This device (DeviceIdentity), 32 lower-case hex digits.
         * @return The prekey, both halves and its signature.
         * @throws std::runtime_error when a key, the id or the device id is malformed.
         */
        static SignedPrekey generateSignedPrekey(const QByteArray& identitySignPrivateKey,
                                                 const QByteArray& serverIdentityKey, const QByteArray& userId,
                                                 const QByteArray& deviceId);

        /**
         * @brief Whether @p spk carries a valid signature for this server, account and device.
         *
         * False for one signed before the signature was bound to them (a
         * prekey from before protocol 54 among them), or for another server
         * or device: such a prekey is replaced rather than published.
         *
         * @param spk The stored prekey.
         * @param identitySignPublicKey The account's Ed25519 public key.
         * @param serverIdentityKey The pinned identity key of the server.
         * @param userId The account, as its decimal id.
         * @param deviceId This device.
         */
        static bool signatureMatches(const SignedPrekey& spk, const QByteArray& identitySignPublicKey,
                                     const QByteArray& serverIdentityKey, const QByteArray& userId,
                                     const QByteArray& deviceId);

        /**
         * @brief Generates one-time prekeys with strictly increasing key ids.
         * @param count How many to generate.
         * @return The new prekeys.
         */
        static QVector<OneTimePrekey> generateOneTimePrekeys(int count = kOpkBatchSize);

        /**
         * @brief Whether this account already has a prekey store on this device.
         * @param accountId The account to check.
         * @return true if a file exists.
         */
        static bool exists(const QString& accountId);

        /**
         * @brief Unseals the stored bundle.
         * @param accountId The account whose prekeys to open.
         * @param masterKey The account's master key.
         * @return The stored bundle.
         * @throws std::runtime_error if absent, if @p masterKey is wrong, or if the file is corrupt.
         */
        static PrekeyBundle load(const QString& accountId, const QByteArray& masterKey);

        /**
         * @brief Seals and writes the whole bundle, replacing any previous file.
         * @param accountId The account to write for.
         * @param masterKey The account's master key.
         * @param bundle The bundle to store.
         */
        static void store(const QString& accountId, const QByteArray& masterKey, const PrekeyBundle& bundle);

        /**
         * @brief Removes a one-time prekey that an incoming handshake has used.
         *
         * Only edits @p bundle; the caller re-persists with store() afterwards.
         * @param bundle The bundle to edit.
         * @param keyId The prekey that was consumed.
         */
        static void consumeOneTimePrekey(PrekeyBundle& bundle, qint64 keyId);

        /**
         * @brief Whether the signed prekey is due to be replaced.
         * @param current The signed prekey in use.
         * @return true once it is older than the rotation period.
         */
        static bool needsRotation(const SignedPrekey& current);

    private:
        /**
         * @brief Where this account's prekey file lives.
         * @param accountId The account to build a path for.
         * @return Absolute path to the sealed file.
         */
        static QString pathFor(const QString& accountId);

        /**
         * @brief Reserves a block of strictly increasing key ids.
         *
         * Clock-seeded but never re-issues an id from this process: overlapping
         * batches would be INSERT IGNOREd away by the server's primary key.
         *
         * @param count How many consecutive ids are needed.
         * @return The first id of the block.
         */
        static qint64 reserveKeyIdBlock(int count);

        /**
         * @brief Serialises a signed prekey for the sealed file.
         * @param spk The prekey to write.
         * @return Its JSON form.
         */
        static QJsonObject spkToJson(const SignedPrekey& spk);

        /**
         * @brief Reads a signed prekey back out of the sealed file.
         * @param o The JSON to read.
         * @return The prekey, default-constructed on missing fields.
         */
        static SignedPrekey spkFromJson(const QJsonObject& o);

        /**
         * @brief Serialises a one-time prekey for the sealed file.
         * @param opk The prekey to write.
         * @return Its JSON form.
         */
        static QJsonObject opkToJson(const OneTimePrekey& opk);

        /**
         * @brief Reads a one-time prekey back out of the sealed file.
         * @param o The JSON to read.
         * @return The prekey, default-constructed on missing fields.
         */
        static OneTimePrekey opkFromJson(const QJsonObject& o);
    };
}
