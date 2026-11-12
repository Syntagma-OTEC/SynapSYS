/**
 * @file DmMessageCrypto.h
 * @brief AEAD envelopes for a single direct message, sealed once for every device (DM-v4).
 * @author SashexSRB
 *
 * Since protocol 54 a message goes to every device of the recipient and every
 * other device of the sender. The text is sealed once, the body, under a
 * fresh random key K; K is then sealed for each device under that device
 * session's ratchet message key, the key envelope:
 *
 *   body = XChaCha20-Poly1305(K, AD "SynapSYS-DM-body-v1\0" || framed(from.server, from.user,
 *                                                                    to.server, to.user, ts))
 *   key  = XChaCha20-Poly1305(message key, K, AD "SynapSYS-DM-v4\0" || framed(from.server, from.user,
 *          from.device, to.server, to.user, to.device, ts, ratchetPub, prevChain, msgNum,
 *          BLAKE2b-256(body nonce || body ciphertext)))
 *
 * The body binds the two people and the time; "to" is the conversation's
 * peer, for the copies sent to one's own devices too (the frame's toUserId).
 * The key envelope binds both devices, the ratchet header and the body it
 * goes with: a body swapped under a key envelope, an envelope replayed to
 * another device, or a header edited by a relay fails to open.
 *
 * Parties are global: their server's identity key and their id there, so the
 * same id on two servers never names the same person.
 */

#pragma once

#include "DmRatchet.h"

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace synapsys::crypto {

    /**
     * @struct DmAddress
     * @brief One party of a direct message, unique across servers, and the device it is on.
     */
    struct DmAddress {
        QByteArray serverIdentityKey; ///< The Ed25519 identity key of the party's server.
        QString userId;               ///< The party's id on that server, as a decimal.
        QString deviceId = {};        ///< The party's device, 32 lower-case hex digits; unused by the body.
    };

    /**
     * @class DmMessageCrypto
     * @brief Seals and opens the body of one direct message, and the key envelope of each device.
     */
    class DmMessageCrypto {
    public:
        /**
         * @struct Encrypted
         * @brief One sealed part, as it travels.
         */
        struct Encrypted {
            QByteArray ciphertext; ///< The sealed bytes, including the authentication tag.
            QByteArray nonce;      ///< The random nonce they were sealed with.
        };

        /** @brief Size of the body key K, in bytes. */
        static constexpr int kBodyKeyBytes = 32;

        /** @brief Largest body ciphertext, in bytes, as the server caps it. */
        static constexpr int kMaxBodyBytes = 96 * 1024;

        /**
         * @brief Seals the text once, under a fresh random body key.
         * @param plaintext The text to seal.
         * @param from The sender (device id not used).
         * @param conversationPeer The person the conversation is with (device id not used).
         * @param timestampMs The send time, bound in.
         * @param bodyKey Receives K (kBodyKeyBytes); seal it for each device with sealKey(), then wipe it.
         * @return The sealed body.
         * @throws std::runtime_error when a party has no server key or id, or the body would exceed kMaxBodyBytes.
         */
        static Encrypted sealBody(const QString& plaintext, const DmAddress& from,
                                  const DmAddress& conversationPeer, qint64 timestampMs, QByteArray& bodyKey);

        /**
         * @brief Opens a body with the key a key envelope gave.
         * @return The text.
         * @throws std::runtime_error on a wrong key, a tampered body, or parties or time other than claimed.
         */
        static QString openBody(const QByteArray& bodyKey, const Encrypted& body, const DmAddress& from,
                                const DmAddress& conversationPeer, qint64 timestampMs);

        /**
         * @brief Seals the body key for one device, under that device session's message key.
         * @param messageKey The ratchet message key (DmRatchet::nextSendingKey()).
         * @param bodyKey K, from sealBody().
         * @param fromDevice The sender and its device.
         * @param toDevice The device it is for: a device of the peer, or another device of one's own.
         * @param timestampMs The send time.
         * @param header The ratchet header that goes with it.
         * @param body The sealed body it goes with.
         * @return The key envelope.
         * @throws std::runtime_error when a party has no server key, id or device id, or a key has the wrong size.
         */
        static Encrypted sealKey(const QByteArray& messageKey, const QByteArray& bodyKey,
                                 const DmAddress& fromDevice, const DmAddress& toDevice, qint64 timestampMs,
                                 const DmRatchet::Header& header, const Encrypted& body);

        /**
         * @brief Opens a key envelope, giving the body key.
         * @param messageKey The ratchet message key (DmRatchet::receivingKey()).
         * @param envelope The key envelope received.
         * @param fromDevice The claimed sender and device.
         * @param toDevice This device.
         * @param timestampMs The claimed send time.
         * @param header The ratchet header that arrived with it.
         * @param body The body that arrived with it.
         * @return K; wipe it when the body is open.
         * @throws std::runtime_error on a wrong key, a tampered envelope, header or body, or another device.
         */
        static QByteArray openKey(const QByteArray& messageKey, const Encrypted& envelope,
                                  const DmAddress& fromDevice, const DmAddress& toDevice, qint64 timestampMs,
                                  const DmRatchet::Header& header, const Encrypted& body);

    private:
        static QByteArray bodyAssociatedData(const DmAddress& from, const DmAddress& to, qint64 timestampMs);
        static QByteArray keyAssociatedData(const DmAddress& from, const DmAddress& to, qint64 timestampMs,
                                            const DmRatchet::Header& header, const Encrypted& body);
    };

}
