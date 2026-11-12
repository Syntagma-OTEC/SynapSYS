/**
 * @file DeviceList.h
 * @brief An account's signed list of devices, and the last verified list of each person (linked devices, 17d).
 * @author SashexSRB
 *
 * The list is the set of devices an account runs on, at a version that only
 * goes up, signed by the account's identity key (IK.sign) over
 * deviceListMessage() (SecureProtocol.h). The server stores it and checks the
 * signature, but cannot add a device: a list it made up does not verify under
 * the pinned identity key.
 *
 * The last list verified for each person, self included, is kept in the
 * pinned-peers store (DmPeerIdentityStore, entry field "devices"), so a server
 * cannot later hand out an older list (fewer devices, or a removed one back)
 * without it being noticed: remember() accepts only the same or a higher
 * version, and one version names one set.
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>

namespace synapsys::network {

    /**
     * @class DeviceList
     * @brief One version of an account's device list, with its signature.
     */
    class DeviceList {
    public:
        /** @brief Most devices one account may have (the server may allow fewer). */
        static constexpr int kMaxDevices = 5;

        quint32 version = 0;   ///< From 1; one up on every change.
        QStringList ids;       ///< The devices, 32 lower-case hex digits each, sorted, unique.
        QByteArray signature;  ///< IK.sign over message(); 64 bytes once signed.

        /**
         * @brief Whether version, ids and signature are well-formed.
         *
         * Version at least 1; 1..kMaxDevices ids, each a device id, sorted
         * and unique; a 64-byte signature when @p requireSignature.
         */
        bool isWellFormed(bool requireSignature = true) const;

        /** @return Whether @p deviceId is on the list. */
        bool contains(const QString& deviceId) const { return ids.contains(deviceId); }

        /**
         * @brief The bytes the identity key signs for this list.
         * @param serverIdentityKey The pinned identity key of the account's server.
         * @param userId The account, as its decimal id.
         */
        QByteArray message(const QByteArray& serverIdentityKey, const QString& userId) const;

        /**
         * @brief Sorts the ids and signs the list with the identity key.
         * @param identitySignPrivateKey The account's Ed25519 private key (64 bytes).
         * @param serverIdentityKey The pinned identity key of the account's server.
         * @param userId The account, as its decimal id.
         * @return false (and no signature) when the list or a key is malformed.
         */
        bool sign(const QByteArray& identitySignPrivateKey, const QByteArray& serverIdentityKey,
                  const QString& userId);

        /**
         * @brief Whether the list is well-formed and its signature verifies under @p identitySignPublicKey.
         * @param identitySignPublicKey The account's Ed25519 public key, as pinned (or one's own).
         * @param serverIdentityKey The pinned identity key of the account's server.
         * @param userId The account, as its decimal id.
         */
        bool verify(const QByteArray& identitySignPublicKey, const QByteArray& serverIdentityKey,
                    const QString& userId) const;

        /**
         * @brief Whether a backup code's recovery may add a device to this list (17d-3), before anything is written.
         *
         * Signed by the identity the code's keyring brought, and no older
         * than the keys it brought (they came with a list of their version).
         *
         * @param identitySignPublicKey The recovered identity's Ed25519 public key.
         * @param serverIdentityKey The pinned identity key of the account's server.
         * @param userId The account, as its decimal id.
         * @param keysVersion The recovered account keys' version.
         */
        bool admitsRecovery(const QByteArray& identitySignPublicKey, const QByteArray& serverIdentityKey,
                            const QString& userId, quint32 keysVersion) const {
            return version >= keysVersion && verify(identitySignPublicKey, serverIdentityKey, userId);
        }

        /**
         * @brief The list as frames carry it: {version, devices: [ids], signature: base64}.
         */
        QJsonObject toJson() const;

        /**
         * @brief Reads a list strictly, as frames carry it (see toJson()).
         *
         * Version a positive integer below 2^32; devices an array of 1..kMaxDevices
         * device ids, sorted and unique; signature base64 of 64 bytes.
         *
         * @return It, or nothing when anything is off.
         */
        static std::optional<DeviceList> fromJson(const QJsonObject& obj);

        /**
         * @brief Ids sorted the one way lists are signed (byte order), duplicates kept.
         */
        static QStringList sorted(QStringList ids);

        // --- The last verified list of each person ----------------------------------

        /**
         * @struct Update
         * @brief What remember() made of a list.
         */
        struct Update {
            enum class Status {
                First,     ///< Nothing was held for this person; now this is.
                Newer,     ///< A higher version than the one held; now this is.
                Same,      ///< The version held, the same devices; nothing changed.
                Stale,     ///< A lower version than the one held: refused.
                Conflict,  ///< The version held with other devices: refused (a forked list).
                Invalid    ///< Malformed, or not storable: refused.
            };

            Status status = Status::Invalid;
            QStringList added;    ///< Devices on the new list and not on the one held (all of them on First).
            QStringList removed;  ///< Devices on the one held and not on the new list.

            /** @return Whether the list is the one held now (First, Newer or Same). */
            bool accepted() const {
                return status == Status::First || status == Status::Newer || status == Status::Same;
            }
        };

        /**
         * @brief Keeps a verified list as the last one known for @p userId, if it is not older.
         *
         * Call only with a list verify() accepted under the person's pinned
         * identity key (one's own for self). A Stale or Conflict answer means
         * the server is handing out a list older than one already seen.
         *
         * @param ownAccountId The local account.
         * @param userId Whose list it is (a contact, or one's own user id).
         * @param masterKey The local account's master key.
         * @param verified The list.
         */
        static Update remember(const QString& ownAccountId, const QString& userId,
                               const QByteArray& masterKey, const DeviceList& verified);

        /**
         * @brief The last list kept for @p userId.
         * @return It, or nothing when none is kept (or what is kept is malformed).
         */
        static std::optional<DeviceList> cached(const QString& ownAccountId, const QString& userId,
                                                const QByteArray& masterKey);

        /**
         * @brief Drops the list kept for @p userId (their identity key changed, or Start over for self).
         */
        static void forget(const QString& ownAccountId, const QString& userId, const QByteArray& masterKey);

        /**
         * @struct Room
         * @brief Whether a device joining a full list takes another's place (17d-3 recovery), and whose.
         */
        struct Room {
            bool needed = false;   ///< The list is full: one device goes for the one joining.
            bool possible = true;  ///< One can go: the list is exactly full and holds another device.
            QString removed;       ///< The device that goes: the one active longest ago.
        };

        /**
         * @brief Which device a recovering device replaces on a full list.
         *
         * The one the server saw longest ago; one it never saw counts as the
         * oldest; of two seen at the same time, the lower id, so every try
         * picks the same one.
         *
         * @param ids The stored list.
         * @param lastActive When the server last saw each device (ms); absent when not known.
         * @param maxDevices The most devices the server allows.
         * @param self The device joining; never the one chosen.
         */
        static Room roomFor(const QStringList& ids, const QHash<QString, qint64>& lastActive, int maxDevices,
                            const QString& self);
    };

}
