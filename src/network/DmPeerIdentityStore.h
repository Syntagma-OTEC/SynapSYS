/**
* @file DmPeerIdentityStore.h
 * @brief Trust-on-first-use pinning for other users' DM identity keys.
 * @author SashexSRB
 *
 * The server signs the key bundles it hands out, so a bundle cannot be forged
 * by a network attacker. It cannot be forged by anyone except the server -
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
 * First contact is still unverified - pinning cannot tell you whether the very
 * first key was already substituted. That is what the safety number is for.
 *
 * Sealed under the account's master key, like every other DM store. See
 * LocalVault.h.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace synapsys::network {

    class DmPeerIdentityStore {
    public:
        /** @brief What a fetched bundle's identity keys look like against what we hold. */
        enum class Trust {
            FirstContact,  ///< Never seen this peer; nothing to compare against.
            Match,         ///< Same keys as last time.
            Changed        ///< Different keys. Either they reinstalled, or this is an attack.
        };

        struct PeerIdentity {
            QByteArray dhPublicKey;
            QByteArray signPublicKey;
            qint64     firstSeenMs = 0;

            /**
             * @brief The user compared the safety number out of band and confirmed it.
             *
             * Pinning survives without this; it only records that first contact
             * was checked by a human rather than taken on trust.
             */
            bool verified = false;

            bool isValid() const { return !dhPublicKey.isEmpty() && !signPublicKey.isEmpty(); }
        };

        /**
         * @brief Compares @p dhPublicKey / @p signPublicKey against what is pinned.
         *
         * Does not write. A caller that gets Changed must decide what to do
         * before anything is recorded - silently re-pinning would make the
         * store useless.
         */
        static Trust check(const QString& ownAccountId,
                           const QString& peerUserId,
                           const QByteArray& masterKey,
                           const QByteArray& dhPublicKey,
                           const QByteArray& signPublicKey);

        /**
         * @brief Records these keys for @p peerUserId, replacing anything held.
         *
         * Used both for first contact and to accept a change the user has
         * approved. Accepting a change clears the verified flag: whatever was
         * confirmed out of band was confirmed about the old key.
         */
        static void pin(const QString& ownAccountId,
                        const QString& peerUserId,
                        const QByteArray& masterKey,
                        const QByteArray& dhPublicKey,
                        const QByteArray& signPublicKey);

        /** @brief The pinned entry for @p peerUserId, or an invalid one if none. */
        static PeerIdentity load(const QString& ownAccountId,
                                 const QString& peerUserId,
                                 const QByteArray& masterKey);

        /** @brief Marks the pinned entry as confirmed out of band. No-op if unpinned. */
        static void setVerified(const QString& ownAccountId,
                                const QString& peerUserId,
                                const QByteArray& masterKey,
                                bool verified);

        /**
         * @brief A number both sides can compute and read to each other.
         *
         * Derived from both identities, ordered so that it does not matter who
         * is asking - if the two of you see the same number over a channel the
         * server does not control, neither key was substituted.
         *
         * Formatted like identityFingerprint() so it reads the same way as the
         * server fingerprint people already compare.
         */
        static QString safetyNumber(const QByteArray& ownDhPublicKey,
                                    const QByteArray& ownSignPublicKey,
                                    const QByteArray& peerDhPublicKey,
                                    const QByteArray& peerSignPublicKey);

    private:
        static QString pathFor(const QString& ownAccountId);
    };

}
