/**
 * @file DmRatchet.h
 * @brief Double Ratchet over the X3DH session secret.
 * @author SashexSRB
 *
 * X3DH agrees one secret per conversation. Using it directly as the message key
 * for the conversation's whole life is what SECURITY.md called out: compromise
 * that key once and every message, back to the first, decrypts. This replaces
 * it with a key that moves.
 *
 * Two ratchets turn independently:
 *
 *  - A symmetric chain, one step per message. Each step produces a message key
 *    and replaces the chain key with its successor, and the step is one-way, so
 *    a key recovered from a device cannot reproduce the keys of earlier
 *    messages. That is forward secrecy.
 *
 *  - A Diffie-Hellman ratchet, one step per change of direction. Each side
 *    carries a ratchet key pair and puts its public half in every message
 *    header; seeing a new one from the peer mixes a fresh DH output into the
 *    root key and starts new chains. An attacker who learns the whole state
 *    therefore loses the conversation again as soon as the peer replies with a
 *    new ratchet key. That is post-compromise recovery.
 *
 * Messages arrive out of order, because the server mailboxes them while a
 * recipient is offline and delivers them alongside live traffic, so keys for
 * skipped messages are derived and kept until the message shows up. That store
 * is bounded: see kMaxSkip and kMaxSkippedKeys.
 *
 * This class is pure state machine. It does no I/O, holds no files and talks to
 * no network; DmSessionStore persists a State and DmMessageCrypto encrypts with
 * the keys it hands out.
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QJsonObject>
#include <QString>
#include <QtGlobal>

namespace synapsys::crypto {

    /**
     * @class DmRatchet
     * @brief The Double Ratchet state machine: message keys in, message keys out.
     */
    class DmRatchet {
    public:
        /**
         * @brief What travels in clear alongside every message.
         *
         * Not secret, but not unauthenticated either: DmMessageCrypto binds the
         * whole header into the AEAD associated data, so a relay that edits a
         * message number or swaps a ratchet key produces a decryption failure
         * rather than a silently mis-ordered conversation.
         */
        struct Header {
            QByteArray ratchetPublicKey;        ///< Sender's current ratchet public key.
            quint32    previousChainLength = 0; ///< Messages the sender's previous chain held.
            quint32    messageNumber       = 0; ///< Index of this message within its chain.
        };

        /**
         * @struct State
         * @brief One conversation's ratchet, between messages.
         */
        struct State {
            QByteArray rootKey;           ///< Current root key, mixed forward on every DH step.

            QByteArray sendPrivateKey;    ///< Our ratchet private half.
            QByteArray sendPublicKey;     ///< ...and the public half we advertise.
            QByteArray receivePublicKey;  ///< The peer's, empty until we have heard from them.

            QByteArray sendChainKey;      ///< Empty on the responder until it first replies.
            QByteArray receiveChainKey;   ///< Empty until the peer's first message arrives.

            quint32 sendCount        = 0; ///< Messages sent in the current sending chain.
            quint32 receiveCount     = 0; ///< Messages received in the current receiving chain.
            quint32 previousSendCount = 0; ///< Length of the sending chain before the last DH step.

            /**
             * @brief Keys for messages that were skipped over, by "<ratchet key>|<n>".
             *
             * A message that never arrives leaves its key here until it is
             * pushed out: the store holds kMaxSkippedKeys, and past that the
             * oldest goes to make room, so that a gap can always be crossed.
             */
            QHash<QString, QByteArray> skipped;

            /** @brief The ids in skipped, oldest first: the order they are pushed out in. */
            QList<QString> skippedOrder;

            /**
             * @brief When each key in skipped was put there, in ms since the epoch.
             *
             * Kept no longer than kSkippedKeyLifetimeMs. A key read from a
             * store written before this was kept counts from when it was read.
             */
            QHash<QString, qint64> skippedAtMs;

            /**
             * @brief Whether this state was ever initialised.
             * @return true if it holds a root key of the right size.
             */
            bool isValid() const { return rootKey.size() == 32; }
        };

        /**
         * @brief Starting state for the side that sent the X3DH request.
         *
         * Takes the first DH step here, against the responder's signed prekey,
         * so the initiator can send before hearing anything back.
         *
         * @param x3dhSecret The secret X3DH agreed.
         * @param peerSpkPublicKey The responder's signed prekey.
         * @return A state with a sending chain ready.
         */
        static State initiator(const QByteArray& x3dhSecret, const QByteArray& peerSpkPublicKey);

        /**
         * @brief Starting state for the side that answered.
         *
         * Its signed prekey pair is its first ratchet key pair. It has no
         * sending chain until the initiator's first message arrives.
         *
         * @param x3dhSecret The secret X3DH agreed.
         * @param ownSpkPrivateKey The private half of our own signed prekey.
         * @return A state that can receive but not yet send.
         */
        static State responder(const QByteArray& x3dhSecret, const QByteArray& ownSpkPrivateKey);

        /**
         * @brief Takes the next message key from the sending chain.
         * @param state The ratchet to step, edited in place.
         * @param outHeader Receives the header to send with the message.
         * @return The message key, good for exactly one message.
         * @throws std::runtime_error if there is no sending chain yet, which
         *         means a responder tried to speak before hearing anything.
         */
        static QByteArray nextSendingKey(State& state, Header& outHeader);

        /**
         * @brief The key for an arriving message, ratcheting if the header calls for it.
         *
         * Covers a skipped message, one in the current chain, and the first of
         * a new chain, without the caller knowing which happened.
         *
         * @param state The ratchet to step, edited in place.
         * @param header The header that arrived with the message.
         * @return The message key to decrypt with.
         * @throws std::runtime_error if the header asks to skip more than
         *         kMaxSkip messages or the skipped store is full, either of
         *         which would let a peer force unbounded work on demand.
         */
        static QByteArray receivingKey(State& state, const Header& header);

        /**
         * @brief Removes a skipped key once its message has actually decrypted.
         * @param state The ratchet to edit.
         * @param header The header of the message that decrypted.
         */
        static void consumeSkipped(State& state, const Header& header);

        /**
         * @brief Drops the skipped keys held longer than kSkippedKeyLifetimeMs.
         *
         * receivingKey() does this first, with the time now.
         *
         * @param state The ratchet to edit.
         * @param nowMs The time now, in ms since the epoch.
         */
        static void expireSkipped(State& state, qint64 nowMs);

        /**
         * @brief Serialises a state for DmSessionStore.
         * @param state The state to write.
         * @return Its JSON form.
         */
        static QJsonObject toJson(const State& state);

        /**
         * @brief Reads a state back out of DmSessionStore.
         * @param obj The JSON to read.
         * @return The state, invalid if the object was not one.
         */
        static State       fromJson(const QJsonObject& obj);

        /** @brief Most messages one header may declare missing at once. */
        static constexpr int kMaxSkip = 1000;

        /**
         * @brief Most undelivered message keys held across all chains.
         *
         * Past it the oldest is dropped, and its message can no longer be
         * read. Refusing instead would end the conversation at the next gap,
         * which a server can make by withholding messages.
         */
        static constexpr int kMaxSkippedKeys = 2000;

        /**
         * @brief Longest a skipped key is held: a week.
         *
         * A message that has not come in a week most likely never will, and
         * its key is one more that a stolen session file would open.
         */
        static constexpr qint64 kSkippedKeyLifetimeMs = 7LL * 24 * 60 * 60 * 1000;

    private:
        /**
         * @brief HKDF-SHA256 with the root key as salt.
         * @param rootKey The current root key.
         * @param dhOutput The output of the DH step being mixed in.
         * @param outRootKey Receives the new root key.
         * @param outChainKey Receives the new chain key.
         */
        static void kdfRootKey(const QByteArray& rootKey, const QByteArray& dhOutput,
                                QByteArray& outRootKey, QByteArray& outChainKey);

        /**
         * @brief HMAC-SHA256 with fixed constants, one symmetric chain step.
         * @param chainKey The chain key to step.
         * @param outNextChainKey Receives the successor chain key.
         * @param outMessageKey Receives the message key for this step.
         * @throws std::runtime_error unless the chain key is 32 bytes.
         */
        static void kdfChainKey(const QByteArray& chainKey,
                                 QByteArray& outNextChainKey, QByteArray& outMessageKey);

        /**
         * @brief One X25519 scalar multiplication.
         * @param privateKey Our private half.
         * @param publicKey The peer's public half.
         * @return The shared output.
         * @throws std::runtime_error on an unusable public key.
         */
        static QByteArray dh(const QByteArray& privateKey, const QByteArray& publicKey);

        /**
         * @brief Advances the receiving chain, storing every key passed over.
         * @param state The ratchet to advance.
         * @param until The message number to stop before.
         */
        static void skipMessageKeys(State& state, quint32 until);

        /**
         * @brief Replaces both chains from a newly seen peer ratchet key.
         * @param state The ratchet to step.
         * @param header The header carrying the peer's new ratchet key.
         */
        static void stepDhRatchet(State& state, const Header& header);

        /**
         * @brief The key one skipped message is stored under.
         * @param ratchetPublicKey The chain's ratchet key.
         * @param messageNumber The message's index within that chain.
         * @return The composite key into @ref State::skipped.
         */
        static QString skippedKeyFor(const QByteArray& ratchetPublicKey, quint32 messageNumber);
    };

}
