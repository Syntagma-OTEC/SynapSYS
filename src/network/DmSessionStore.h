/**
* @file DmSessionStore.h
 * @brief On-disk store for one conversation's ratchet state per peer.
 * @author SashexSRB
 *
 * The file is sealed at rest under the account's master key, so the on-disk
 * copy is useless without it. See LocalVault.h.
 */

#pragma once

#include "src/utils/DmRatchet.h"

#include <QByteArray>
#include <QString>

namespace synapsys::network {

    class DmSessionStore {
    public:
        struct Session {
            crypto::DmRatchet::State ratchet;
            bool ephemeral = false;
        };

        /**
         * @brief True if a usable session with @p peerUserId is stored.
         *
         * A file left behind by the pre-ratchet format is not usable and is
         * deleted here rather than reported - see the note on kFormatVersion.
         */
        static bool exists(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Unseals the stored session for @p peerUserId.
         * @throws std::runtime_error if absent, if @p masterKey is wrong, or if the file is corrupt.
         */
        static Session load(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey);

        /**
         * @brief Seals and writes the ratchet state, replacing any previous one.
         *
         * Called after every single message in either direction, not only at
         * handshake: a chain step that is taken in memory and not written back
         * is taken again next time, which means the same key twice.
         */
        static void store(const QString& ownAccountId, const QString& peerUserId,
                           const QByteArray& masterKey,
                           const crypto::DmRatchet::State& ratchet, bool ephemeral);

        /** @brief Deletes the stored session. Ends the conversation's ability to decrypt. */
        static void remove(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Format of the stored file.
         *
         * Version 1 held a single X3DH session key and nothing else. A ratchet
         * cannot be reconstructed from it - the peer's signed prekey, which is
         * the initiator's first ratchet target, was never stored - so there is
         * no in-place upgrade. exists() deletes a v1 file instead, which sends
         * the conversation down the ordinary "no session yet" path and
         * renegotiates. Nothing is lost: DmHistoryStore keeps plaintext.
         *
         * Kept outside the sealed payload so exists() can read it without the
         * master key, which its callers do not always hold.
         */
        static constexpr int kFormatVersion = 2;

    private:
        static QString pathFor(const QString& ownAccountId, const QString& peerUserId);
    };

}
