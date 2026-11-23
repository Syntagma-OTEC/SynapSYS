/**
 * @file DmSessionStore.h
 * @brief On-disk store for the ratchet state of each device session with a peer.
 * @author SashexSRB
 *
 * Since protocol 54 (linked devices) a conversation with a person is a set
 * of device sessions: one ratchet per device of theirs (and per other device
 * of one's own, for the copies of what one sends). Each is kept in
 * dm_session_<account>_<peer>_<device>.json. What is agreed per conversation
 * (history kept or not) is in DmConversationState, not here.
 *
 * Files from before protocol 54 (dm_session_<account>_<peer>.json, one per
 * person) cannot work any more (new prekeys, DM-v4); see
 * DmConversationState::adoptLegacySessions().
 *
 * The file is sealed at rest under the account's master key, so the on-disk
 * copy is useless without it. See LocalVault.h.
 */

#pragma once

#include <QStringList>

#include "src/crypto/DmRatchet.h"

#include <QByteArray>
#include <QObject>
#include <QString>

#include <functional>

namespace synapsys::network {

    /**
     * @class DmSessionStore
     * @brief Seals, reopens and deletes the ratchet state of each device session.
     *
     * GUI thread for everything but load() and store(), which may run on a
     * worker (they then neither read nor fill the in-memory cache).
     */
    class DmSessionStore {
    public:
        /**
         * @struct Session
         * @brief Everything kept about one device session between messages.
         */
        struct Session {
            crypto::DmRatchet::State ratchet; ///< The ratchet, mid-conversation.

            /**
             * @brief A second ratchet that only receives, when both devices set up a session at once.
             *
             * Invalid when there is none. See collide(): one side's first
             * messages were sealed under the session the other side did not
             * keep, and still decrypt with this. Dropped once the active
             * ratchet hears a new ratchet key, kAlternateLifetimeMs after it
             * first decrypted, or with the next setup, whichever comes first.
             */
            crypto::DmRatchet::State alternate;

            /** @brief When the alternate first decrypted a message (ms since the epoch); 0 before. */
            qint64 alternateOpenedAtMs = 0;
        };

        /** @brief How long the alternate is kept once it has decrypted something. */
        static constexpr qint64 kAlternateLifetimeMs = 10LL * 60 * 1000;

        /** @brief Which ratchet opened a message, if any. */
        enum class Opened { None, Active, Alternate };

        /**
         * @brief Whether @p state is an initiator that has heard nothing back yet.
         *
         * Its sending chain was made at setup and nothing has been received
         * on it: a request crossing it from the same device is a collision.
         */
        static bool unansweredInitiator(const crypto::DmRatchet::State& state) {
            return state.isValid() && !state.sendChainKey.isEmpty() && state.receiveChainKey.isEmpty();
        }

        /**
         * @brief The tie-break of a collision: whether this side keeps its initiator.
         *
         * The side with the lower (user id, device id) keeps its own
         * initiator as the active session; the other takes the responder.
         * User ids compare as numbers, device ids as text.
         */
        static bool keepsInitiator(const QString& ownUserId, const QString& ownDeviceId,
                                   const QString& peerUserId, const QString& peerDeviceId) {
            const quint64 own = ownUserId.toULongLong(), peer = peerUserId.toULongLong();
            if (own != peer) return own < peer;
            return ownDeviceId < peerDeviceId;
        }

        /**
         * @brief The session after a request crossed an unanswered initiator of the same device.
         *
         * The lower side keeps its initiator active and the responder as the
         * receive-only alternate; the higher side takes the responder and
         * keeps its old initiator as the alternate. Either way both sides
         * read what the other sent under either session.
         *
         * @param initiator The unanswered initiator held.
         * @param responder The responder the request just made.
         * @param keepInitiator keepsInitiator() for this side.
         */
        static Session collide(const crypto::DmRatchet::State& initiator, const crypto::DmRatchet::State& responder,
                               bool keepInitiator) {
            Session out;
            out.ratchet = keepInitiator ? initiator : responder;
            out.alternate = keepInitiator ? responder : initiator;
            return out;
        }

        /**
         * @brief Whether a device request crosses the session held, rather than replacing it.
         *
         * Only a silent device request whose sender held no session with
         * this device when it built it (@p replaces false), against an
         * initiator held here that has heard nothing back: two first setups
         * at once. A request that replaces a session the sender dropped, or a
         * person's request, simply takes the place of whatever is held.
         *
         * @param held The session held with the requesting device (invalid when none).
         * @param deviceRequest Whether the request is a silent device session.
         * @param replaces The request's replaces flag.
         */
        static bool crosses(const crypto::DmRatchet::State& held, bool deviceRequest, bool replaces) {
            return deviceRequest && !replaces && unansweredInitiator(held);
        }

        /**
         * @brief The session to store once a request from a device is completed.
         *
         * A crossing (see crosses()) keeps both, as collide() says; anything
         * else is the responder alone, the session held before is not kept.
         *
         * @param held The session held with the requesting device (an invalid ratchet when none).
         * @param responder The responder the request just made.
         * @param deviceRequest Whether the request is a silent device session.
         * @param replaces The request's replaces flag.
         * @param keepInitiator keepsInitiator() for this side.
         */
        static Session afterRequest(const Session& held, const crypto::DmRatchet::State& responder, bool deviceRequest,
                                    bool replaces, bool keepInitiator) {
            if (crosses(held.ratchet, deviceRequest, replaces)) return collide(held.ratchet, responder, keepInitiator);
            Session out;
            out.ratchet = responder;
            return out;
        }

        /**
         * @brief Opens a received message with the active ratchet, then the alternate.
         *
         * Each is tried on a copy and kept only if @p open accepts the key it
         * gives: a message that decrypts with neither changes nothing. The
         * alternate is never promoted. It goes as soon as the active ratchet
         * opens a message under a ratchet key it had not heard before (the
         * other side has what this side sent there, and sends nothing more
         * under the other session), and at the latest kAlternateLifetimeMs
         * after its first success.
         *
         * @param session The session; updated with what opened the message.
         * @param header The message's ratchet header.
         * @param open Tries a message key; true when it decrypted the message.
         * @param nowMs The time, for the alternate's lifetime.
         * @return Which ratchet opened it.
         */
        static Opened receive(Session& session, const crypto::DmRatchet::Header& header,
                              const std::function<bool(const QByteArray& messageKey)>& open, qint64 nowMs);

        /**
         * @brief Whether a session with this device of the peer is stored.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant (one's own user id for own devices).
         * @param deviceId The device, 32 lower-case hex digits.
         */
        static bool exists(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId);

        /** @return Whether a session with any device of the peer is stored. */
        static bool existsAny(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Everyone the local account has at least one device session with.
         * @param ownAccountId The local account.
         * @return Their user ids, each once.
         */
        static QStringList peers(const QString& ownAccountId);

        /**
         * @brief The devices of a peer a session is stored with.
         * @return Their ids, sorted.
         */
        static QStringList devices(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Unseals the stored session.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param deviceId Their device.
         * @param masterKey The local account's master key.
         * @return The ratchet state.
         * @throws std::runtime_error if absent, if @p masterKey is wrong, or if the file is corrupt.
         */
        static Session load(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId,
                            const QByteArray& masterKey);

        /**
         * @brief Seals and writes the session, replacing any previous one.
         *
         * Must be called after every message in either direction: a chain step
         * taken in memory and not written back is taken again, reusing a key.
         * On disk when it returns; a message received may use storeLater().
         *
         * @throws std::runtime_error when an id is malformed or the file cannot be written.
         */
        static void store(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId,
                          const QByteArray& masterKey, const Session& session);

        /** @brief store() for a bare ratchet state. */
        static void store(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId,
                          const QByteArray& masterKey, const crypto::DmRatchet::State& ratchet);

        /**
         * @brief Records a session that came of a message received, written a moment later.
         *
         * Kept in memory at once, where load() finds it, and written on a
         * thread of its own after a short wait, so a backlog of messages is a
         * write, not one each. Not for what is sent: a chain step taken for a
         * message that goes out must be on disk before it does, which store()
         * does. A session not open here is written now.
         */
        static void storeLater(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId,
                               const QByteArray& masterKey, const Session& session);

        /** @brief Hands everything changed to the writer thread now, without waiting for it. */
        static void flush();

        /**
         * @brief Calls @p done, from the event loop of @p context, once everything changed so far is on disk.
         * @param context Whose thread @p done runs on; not called if it is gone.
         * @param done Told whether every write since the last such call worked.
         */
        static void whenDurable(QObject* context, std::function<void(bool ok)> done);

        /**
         * @brief Seals what is open under @p newKey from now on, where it was opened with @p oldKey.
         *
         * For a rotation (LocalVault::beginRotation): the open sessions
         * stay open, and what waits to be written is written under the new
         * key.
         */
        static void replaceKey(const QByteArray& oldKey, const QByteArray& newKey);

        /**
         * @brief Writes everything out, then drops the open sessions and their key from memory.
         *
         * Call on logout, and before anything removes the account's files.
         */
        static void closeAll();

        /**
         * @brief Deletes one device session (the device was removed from the peer's list).
         */
        static void remove(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId);

        /**
         * @brief Deletes every device session with the peer, ending the conversation's ability to decrypt.
         */
        static void removeAll(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @struct FirstPart
         * @brief What a request to one device of a linked server's person sends with the first message (17g-2).
         */
        struct FirstPart {
            QString deviceId;
            QByteArray ephemeralPublicKey;   ///< X25519, 32 bytes.
            qint64 spkKeyId = 0;
            bool hasOpk = false;
            qint64 opkKeyId = 0;
        };

        /**
         * @brief Keeps, sealed, the requests a found lookup made ready, until the first message carries them: the
         *        sessions are stored at once, so after a restart the first message still goes as DM_REQUEST with
         *        `first`, never as an ordinary send. File "dm_first_<account>_<peer>.json".
         * @param quiet A friend request's (17h): no row while it waits, after a restart too.
         */
        static void storePendingFirst(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                                      const QList<FirstPart>& parts, bool sent = false, bool quiet = false);

        /**
         * @return The requests waiting for the peer's first message; empty when none (or unreadable).
         * @param sent Set to whether the requests went already (stored with @p sent true, no parts): waiting for
         *        the accept, which completes them after a restart too.
         * @param quiet Set to whether it is a friend request's (stored with @p quiet true).
         */
        static QList<FirstPart> loadPendingFirst(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                                                 bool* sent = nullptr, bool* quiet = nullptr);

        /** @return Whether requests wait for the peer's first message. */
        static bool pendingFirstExists(const QString& ownAccountId, const QString& peerUserId);

        /** @brief The first message went (or the conversation ended): nothing waits any more. */
        static void removePendingFirst(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Format of the stored file: 3 since protocol 54 (ratchet only, per device).
         *
         * Kept outside the sealed payload so it can be read without the master key.
         */
        static constexpr int kFormatVersion = 3;

    private:
        /**
         * @brief Where this device session's file lives.
         * @return Absolute path to the sealed file, empty when an id is malformed.
         */
        static QString pathFor(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId);
    };

}
