/**
 * @file SyncPeer.h
 * @brief The crypto of sibling catch-up: two of the account's devices swap log entries over the relay (17d-2).
 * @author SashexSRB
 *
 * A returning device (the asker) and an online sibling (the giver) talk over
 * SYNC_PEER_MSG payloads, which the server relays without reading. Both hold
 * the account's SK; no words are typed, so no CPace: the keys come from SK.
 *
 * Handshake, one hello each way, the asker first:
 *
 *   hello    = {t: "hello", v: skv, n: b64 nonce (24 random bytes), heads: b64 sealed}
 *   sealed   = XChaCha20-Poly1305(K_auth, nonce n, AD, {deviceId: {c, h}} as compact JSON)
 *   K_auth   = SyncCrypto::peerAuthKey(SK, both device ids)
 *   AD       = "SynapSYS/sync/peer/hello/v1" || framed(sender id) || framed(receiver id)
 *              || framed(skv, 4 bytes big-endian) || framed(sender's n) || framed(the asker's n, giver only)
 *
 * Opening a hello proves its sender holds SK; the giver's names the asker's
 * nonce, so the asker knows it is fresh. Then
 *
 *   K       = SyncCrypto::peerKey(SK, ids, both nonces)
 *   stream  = crypto_secretstream_xchacha20poly1305, one per direction, under
 *             BLAKE2b-256(key = K, "SynapSYS/sync/peer/stream/v1" || framed(sender id))
 *
 * Each side's first stream payload starts with the stream's 24-byte header.
 * Opening it proves to the giver that the asker is not a replayed hello
 * (confirmed()). Every payload is one stream message (TAG_MESSAGE, the last
 * TAG_FINAL) of at most kMaxPayloadBytes. The messages carry a byte stream of
 * records, which may span messages: type (1 byte), length (4 bytes,
 * big-endian), bytes:
 *
 *   'E'  kind (1 byte, SyncCrypto::Kind) || the entry's plaintext (SyncEntry JSON)
 *   'F'  {entries: count}, the last record, ending the TAG_FINAL message
 *
 * The reader refuses a payload that does not open (tampered, replayed,
 * reordered, the other direction's, another session's), a record over the
 * entry limit, anything after the end, and a final message without a whole
 * 'F'. Truncation shows as a stream that never finishes. Checking entries
 * against the chains (SyncEntry::parse(), SyncChain::apply()) is the caller's.
 */

#pragma once

#include "SyncCrypto.h"
#include "SyncEntry.h"

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <QtGlobal>

#include <sodium.h>

#include <optional>

namespace synapsys::network {

    /**
     * @class SyncPeer
     * @brief One device's side of a catch-up session: handshake, then a stream each way.
     *
     * Not thread-safe; may run on a worker.
     */
    class SyncPeer {
    public:
        /** @brief Largest payload on the wire, in bytes (as the link transfer's). */
        static constexpr int kMaxPayloadBytes = 160 * 1024;

        /** @brief Size of a hello nonce, in bytes. */
        static constexpr int kNonceBytes = 24;

        /** @brief Largest hello, in bytes. */
        static constexpr int kMaxHelloBytes = 16 * 1024;

        /** @brief Most heads a hello carries. */
        static constexpr int kMaxHeads = 64;

        /** @brief Who started: the returning device asks, the sibling gives. */
        enum class Role { Asker, Giver };

        /** @brief Where a session stands. */
        enum class Status {
            Handshake,  ///< Hellos not both done.
            Open,       ///< Streaming.
            Finished,   ///< Both streams ended whole.
            Failed      ///< Final; see error().
        };

        /**
         * @struct Entry
         * @brief One entry as it travels: its kind and plaintext.
         */
        struct Entry {
            SyncCrypto::Kind kind = SyncCrypto::Kind::Item;
            QByteArray plaintext;
        };

        /**
         * @param sk The account's SK of version @p skv (32 bytes); both sides must use the same.
         * @param skv Its version.
         * @param ownDeviceId This device.
         * @param peerDeviceId The sibling (from SYNC_PEER_PAIRED).
         * @param role This device's role (from SYNC_PEER_PAIRED).
         * @param ownHeads This device's heads (SyncChain::heads()), sent in its hello.
         */
        SyncPeer(const QByteArray& sk, quint32 skv, const QString& ownDeviceId, const QString& peerDeviceId,
                 Role role, const QMap<QString, SyncEntry::Head>& ownHeads);
        ~SyncPeer();

        SyncPeer(const SyncPeer&) = delete;
        SyncPeer& operator=(const SyncPeer&) = delete;

        /**
         * @brief This device's hello.
         * @return The payload: the asker's at once, the giver's once acceptHello() took the asker's;
         *         empty when it is not this side's turn, it was made already, or the session failed.
         */
        QByteArray hello();

        /**
         * @brief Takes the peer's hello.
         * @return Whether it opened (the giver's must name this asker's nonce); false fails the session.
         */
        bool acceptHello(const QByteArray& payload);

        /** @return The heads the peer sent in its hello (empty before). */
        QMap<QString, SyncEntry::Head> peerHeads() const { return peerHeads_; }

        /**
         * @brief Queues one entry to send.
         * @return false before the handshake is done, after finish(), on failure, or for an entry over
         *         SyncCrypto::kMaxPlainBytes.
         */
        bool push(SyncCrypto::Kind kind, const QByteArray& plaintext);

        /** @brief No more entries: the stream ends with 'F' in its last payload. */
        void finish();

        /**
         * @brief The next stream payload to send.
         * @return At most kMaxPayloadBytes; empty when nothing is queued, the stream ended or the session failed.
         */
        QByteArray next();

        /** @return Whether next() has something to send. */
        bool hasPending() const;

        /**
         * @brief Consumes the peer's next stream payload, in order.
         * @return The status after it; Failed is final.
         */
        Status consume(const QByteArray& payload);

        /** @return The entries received since the last call. */
        QList<Entry> takeEntries();

        /** @return Whether the peer's stream opened: it holds SK and this session is fresh. */
        bool confirmed() const { return pullStarted_; }

        bool sentEnd() const { return pushEnded_; }      ///< This side's 'F' went out.
        bool peerEnded() const { return pullEnded_; }    ///< The peer's whole stream arrived.
        Status status() const { return status_; }
        QString error() const { return error_; }          ///< What went wrong, for logs.

    private:
        QByteArray helloAd(const QString& sender, const QString& receiver, const QByteArray& senderNonce,
                           const QByteArray& askerNonce) const;
        bool startStreams();
        bool takeRecords(bool lastMessage);
        Status fail(const QString& why);

        /** @brief Wipes the keys, buffers, entries and stream states this peer holds. */
        void wipeSecrets();

        void updateStatus();

        Role role_;
        quint32 skv_ = 0;
        QString ownId_;
        QString peerId_;
        QByteArray sk_;
        QByteArray authKey_;
        QByteArray ownNonce_;
        QByteArray peerNonce_;
        QMap<QString, SyncEntry::Head> ownHeads_;
        QMap<QString, SyncEntry::Head> peerHeads_;
        bool helloSent_ = false;
        bool helloTaken_ = false;

        Status status_ = Status::Handshake;
        QString error_;

        crypto_secretstream_xchacha20poly1305_state push_{};
        crypto_secretstream_xchacha20poly1305_state pull_{};
        QByteArray pushHeader_;
        QByteArray pullKey_;
        bool pushStarted_ = false;
        bool pullStarted_ = false;
        bool finishing_ = false;
        bool pushEnded_ = false;
        bool pullEnded_ = false;

        QByteArray outBuffer_;   ///< Records not yet in a message.
        qint64 pushed_ = 0;
        QByteArray inBuffer_;    ///< Received bytes not yet a whole record.
        qint64 received_ = 0;
        QList<Entry> entries_;
    };

}
