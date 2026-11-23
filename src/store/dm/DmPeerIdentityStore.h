/**
 * @file DmPeerIdentityStore.h
 * @brief Trust-on-first-use pinning for other users' DM identity keys.
 * @author SashexSRB
 *
 * The server signs the key bundles it hands out, so a bundle cannot be forged
 * by a network attacker. It cannot be forged by anyone except the server,
 * which is exactly the gap SECURITY.md names as the most significant one open:
 * a malicious or compromised operator can hand you a key it holds the private
 * half of, and read everything you send to that user.
 *
 * Signature checking cannot close that, because the substituted bundle carries
 * a perfectly valid signature. What closes it is noticing that the key is not
 * the one you saw last time. This is the same trust-on-first-use pinning the
 * client already applies to the server's own identity (see ServerTrustStore),
 * applied per peer.
 *
 * First contact is still unverified, since pinning cannot tell you whether the
 * very first key was already substituted. That is what the safety number is for.
 *
 * Sealed under the account's master key, like every other DM store. See
 * LocalVault.h.
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QtGlobal>

#include "src/crypto/DmMessageCrypto.h"

namespace synapsys::network {

    /**
     * @class DmPeerIdentityStore
     * @brief Pins peers' identity keys and reports when one changes.
     */
    class DmPeerIdentityStore {
    public:
        /** @brief What a fetched bundle's identity keys look like against what we hold. */
        enum class Trust {
            FirstContact,  ///< Never seen this peer; nothing to compare against.
            Match,         ///< Same keys as last time.
            Changed        ///< Different keys. Either they reinstalled, or this is an attack.
        };

        /**
         * @struct PeerIdentity
         * @brief One peer's pinned keys and what is known about them.
         */
        struct PeerIdentity {
            QByteArray dhPublicKey;   ///< The peer's pinned X25519 identity key.
            QByteArray signPublicKey; ///< The peer's pinned Ed25519 identity key.
            qint64     firstSeenMs = 0; ///< When these keys were first pinned.

            /**
             * @brief The user compared the safety number out of band and confirmed it.
             *
             * Pinning survives without this; it only records that first contact
             * was checked by a human rather than taken on trust.
             */
            bool verified = false;

            /** @brief How it was verified (17b): "words", "call", "link"; empty when not said, or not verified. */
            QString verifiedBy;

            /** @brief When it was marked verified here, for "You verified robin on 12 Nov."; 0 when not known. */
            qint64 verifiedAtMs = 0;

            /**
             * @brief The server part of the contact link that verified a linked server's person (17g-3b): 32 lower-case
             *        hex digits, the first half of their server's fingerprint; empty when not verified by such a link.
             *        Kept so a later key of their server is told apart from the one the link vouched for.
             */
            QString linkServerFp;

            /**
             * @brief Whether this entry holds a pinned identity at all.
             * @return true if both keys are present.
             */
            bool isValid() const { return !dhPublicKey.isEmpty() && !signPublicKey.isEmpty(); }
        };

        /**
         * @brief Compares a fetched pair of keys against what is pinned.
         *
         * Never writes: re-pinning a changed key without asking the user would
         * make the store pointless.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The peer the keys claim to belong to.
         * @param masterKey The local account's master key.
         * @param dhPublicKey The X25519 key just fetched.
         * @param signPublicKey The Ed25519 key just fetched.
         * @return Whether this is first contact, a match, or a change.
         */
        static Trust check(const QString& ownAccountId,
                           const QString& peerUserId,
                           const QByteArray& masterKey,
                           const QByteArray& dhPublicKey,
                           const QByteArray& signPublicKey);

        /**
         * @brief Records these keys for a peer, replacing anything held.
         *
         * Clears the verified flag, because what was confirmed out of band was
         * confirmed about the old key.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The peer to pin.
         * @param masterKey The local account's master key.
         * @param dhPublicKey The X25519 key to pin.
         * @param signPublicKey The Ed25519 key to pin.
         * @param name The name the peer goes by now, for nameTakenByAnother().
         */
        static void pin(const QString& ownAccountId,
                        const QString& peerUserId,
                        const QByteArray& masterKey,
                        const QByteArray& dhPublicKey,
                        const QByteArray& signPublicKey,
                        const QString& name = QString());

        /**
         * @brief Whether a peer other than @p peerUserId was pinned under @p name, or one that looks like it.
         *
         * Names come from the server, and so does which account goes by
         * which. A new account under the name of someone already talked to
         * is first contact as far as keys go, yet not the person the user
         * thinks it is; this is how that is noticed.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The account now going by @p name.
         * @param masterKey The local account's master key.
         * @param name The name, compared by utils::lookAlikeKey().
         */
        static bool nameTakenByAnother(const QString& ownAccountId, const QString& peerUserId,
                                       const QByteArray& masterKey, const QString& name);

        /**
         * @brief Records the name a pinned peer goes by now, after a rename.
         * @param ownAccountId The local account.
         * @param peerUserId The pinned peer.
         * @param masterKey The local account's master key.
         * @param name Its current name.
         */
        static void noteName(const QString& ownAccountId, const QString& peerUserId,
                             const QByteArray& masterKey, const QString& name);

        /**
         * @brief The pinned entry for a peer.
         * @param ownAccountId The local account.
         * @param peerUserId The peer to look up.
         * @param masterKey The local account's master key.
         * @return The entry, or an invalid one if the peer is not pinned.
         */
        static PeerIdentity load(const QString& ownAccountId,
                                 const QString& peerUserId,
                                 const QByteArray& masterKey);

        /**
         * @brief Marks the pinned entry as confirmed out of band.
         * @param ownAccountId The local account.
         * @param peerUserId The peer to mark.
         * @param masterKey The local account's master key.
         * @param verified Whether the safety number was confirmed.
         * @param by How (17b): "words", "call" or "link"; kept with the time while verified.
         */
        static void setVerified(const QString& ownAccountId,
                                const QString& peerUserId,
                                const QByteArray& masterKey,
                                bool verified,
                                const QString& by = QString());

        /**
         * @brief Notes the server part of the contact link a person was verified by (17g-3b); dropped again with the
         *        verification or a new key.
         * @param ownAccountId The local account.
         * @param peerUserId The pinned peer.
         * @param masterKey The local account's master key.
         * @param serverFpHex 32 lower-case hex digits; anything else is not kept.
         */
        static void setLinkServer(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                                  const QString& serverFpHex);

        /**
         * @brief A number both sides can compute and read to each other.
         *
         * Covers both people, each by their server, their id there and their two
         * identity keys, under a versioned domain of its own. Ordered so both
         * sides get the same string, and formatted like identityFingerprint()
         * so it reads like the server fingerprint.
         *
         * @param own This account.
         * @param ownDhPublicKey Our X25519 identity key.
         * @param ownSignPublicKey Our Ed25519 identity key.
         * @param peer The other person.
         * @param peerDhPublicKey The peer's X25519 identity key.
         * @param peerSignPublicKey The peer's Ed25519 identity key.
         * @return A string like "a1b2:c3d4:...".
         */
        static QString safetyNumber(const crypto::DmAddress& own,
                                    const QByteArray& ownDhPublicKey,
                                    const QByteArray& ownSignPublicKey,
                                    const crypto::DmAddress& peer,
                                    const QByteArray& peerDhPublicKey,
                                    const QByteArray& peerSignPublicKey);

        /**
         * @brief Which peers are pinned and verified, from one read of the file.
         *
         * For a list that shows every conversation's badge at once, instead of
         * opening and decrypting the whole file again for each.
         *
         * @param ownAccountId The local account.
         * @param masterKey The local account's master key.
         * @return The ids of the peers whose safety number was confirmed.
         */
        static QSet<QString> verifiedPeers(const QString& ownAccountId, const QByteArray& masterKey);

        /**
         * @brief Whether a pinned-peers file that no longer opened was set aside since the last call.
         *
         * Every peer then looks like a first contact again, and the user is
         * told so once, by the caller.
         *
         * @return true once per damaged file found.
         */
        static bool takeDamaged();

        /**
         * @brief The last verified device list kept for a person, as stored: {version, ids, signature}.
         *
         * Raw storage for DeviceList::cached(); read it through that.
         *
         * @param ownAccountId The local account.
         * @param userId A contact, or one's own user id.
         * @param masterKey The local account's master key.
         * @return The object, empty when none is kept.
         */
        static QJsonObject deviceListEntry(const QString& ownAccountId, const QString& userId,
                                           const QByteArray& masterKey);

        /**
         * @brief Replaces the device list kept for a person; an empty object drops it.
         *
         * Raw storage for DeviceList::remember(), which applies the version
         * rules; write it through that. Makes an entry for a person not
         * pinned (one's own user id), which load() still reports as not pinned.
         *
         * @throws std::runtime_error when the file cannot be written.
         */
        static void setDeviceListEntry(const QString& ownAccountId, const QString& userId,
                                       const QByteArray& masterKey, const QJsonObject& devices);

    private:
        /**
         * @brief Where this account's pinned peers are stored.
         * @param ownAccountId The local account.
         * @return Absolute path to the sealed file.
         */
        static QString pathFor(const QString& ownAccountId);
    };

}
