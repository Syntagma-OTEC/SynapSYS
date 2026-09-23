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
 * Messages arrive out of order - the server mailboxes them while a recipient is
 * offline and delivers them alongside live traffic - so keys for messages that
 * have been skipped are derived and kept until the message shows up. That store
 * is bounded: see kMaxSkip and kMaxSkippedKeys.
 *
 * This class is pure state machine. It does no I/O, holds no files and talks to
 * no network; DmSessionStore persists a State and DmMessageCrypto encrypts with
 * the keys it hands out.
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QtGlobal>

namespace synapsys::crypto {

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

        struct State {
            QByteArray rootKey;

            QByteArray sendPrivateKey;    ///< Our ratchet private half.
            QByteArray sendPublicKey;     ///< ...and the public half we advertise.
            QByteArray receivePublicKey;  ///< The peer's, empty until we have heard from them.

            QByteArray sendChainKey;      ///< Empty on the responder until it first replies.
            QByteArray receiveChainKey;   ///< Empty until the peer's first message arrives.

            quint32 sendCount        = 0;
            quint32 receiveCount     = 0;
            quint32 previousSendCount = 0;

            /**
             * @brief Keys for messages that were skipped over, by "<ratchet key>|<n>".
             *
             * A message that never arrives leaves its key here forever, which is
             * why the size is capped rather than trusted to resolve itself.
             */
            QHash<QString, QByteArray> skipped;

            bool isValid() const { return rootKey.size() == 32; }
        };

        /**
         * @brief Starting state for the side that sent the X3DH request.
         *
         * The initiator can send immediately, so it takes the first DH step here
         * against the responder's signed prekey - the only ratchet key of theirs
         * it can possibly know before they have said anything.
         */
        static State initiator(const QByteArray& x3dhSecret, const QByteArray& peerSpkPublicKey);

        /**
         * @brief Starting state for the side that answered.
         *
         * Its signed prekey pair *is* its first ratchet key pair, which is what
         * lets the initiator address it before either has ratcheted. It has no
         * sending chain until the initiator's first message arrives, because
         * until then there is nothing to derive one from.
         */
        static State responder(const QByteArray& x3dhSecret, const QByteArray& ownSpkPrivateKey);

        /**
         * @brief Takes the next message key from the sending chain.
         *
         * @param outHeader Receives the header to send with the message.
         * @throws std::runtime_error if there is no sending chain yet, which
         *         means a responder tried to speak before hearing anything.
         */
        static QByteArray nextSendingKey(State& state, Header& outHeader);

        /**
         * @brief The key for an arriving message, ratcheting if the header calls for it.
         *
         * Handles all three cases without the caller knowing which happened: a
         * message already skipped past (its key comes out of the store), a
         * message in the current chain, and the first message of a new chain
         * after the peer ratcheted.
         *
         * @throws std::runtime_error if the header asks us to skip more than
         *         kMaxSkip messages, or the skipped store is full. Both mean
         *         something is wrong that deriving thousands of keys will not
         *         fix, and a peer that can make us do unbounded work on demand
         *         is a denial of service.
         */
        static QByteArray receivingKey(State& state, const Header& header);

        /** @brief Removes a skipped key once its message has actually decrypted. */
        static void consumeSkipped(State& state, const Header& header);

        static QJsonObject toJson(const State& state);
        static State       fromJson(const QJsonObject& obj);

        /** @brief Most messages one header may declare missing at once. */
        static constexpr int kMaxSkip = 1000;

        /** @brief Most undelivered message keys held across all chains. */
        static constexpr int kMaxSkippedKeys = 2000;

    private:
        /** @brief HKDF-SHA256 with the root key as salt: (rootKey, dh) -> (newRoot, chainKey). */
        static void kdfRootKey(const QByteArray& rootKey, const QByteArray& dhOutput,
                                QByteArray& outRootKey, QByteArray& outChainKey);

        /** @brief HMAC-SHA256 with fixed constants: ck -> (nextCk, messageKey). */
        static void kdfChainKey(const QByteArray& chainKey,
                                 QByteArray& outNextChainKey, QByteArray& outMessageKey);

        /** @brief One X25519 scalar multiplication. @throws on an unusable public key. */
        static QByteArray dh(const QByteArray& privateKey, const QByteArray& publicKey);

        /** @brief Advances the receiving chain to @p until, storing every key passed over. */
        static void skipMessageKeys(State& state, quint32 until);

        /** @brief Replaces both chains from a newly seen peer ratchet key. */
        static void stepDhRatchet(State& state, const Header& header);

        static QString skippedKeyFor(const QByteArray& ratchetPublicKey, quint32 messageNumber);
    };

}
