/**
* @file DmMessageCrypto.h
 * @brief AEAD envelope for a single direct message.
 * @author SashexSRB
 *
 * XChaCha20-Poly1305 over a single message key taken from DmRatchet, with
 * sender, recipient, timestamp and the ratchet header bound in as associated
 * data, so a relayed ciphertext cannot be replayed into a different
 * conversation, re-dated, or renumbered into a different position in the chain.
 * Sender and recipient are global: their server's identity key and their id
 * there, so the same id on two servers never names the same person.
 *
 * Binding the header matters as much as binding the sender. It travels in
 * clear, and a server that could edit it unnoticed could make a client skip
 * and discard message keys it will need.
 */

#pragma once

#include "DmRatchet.h"

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace synapsys::crypto {

    /**
     * @struct DmAddress
     * @brief One party of a direct message, unique across servers.
     */
    struct DmAddress {
        QByteArray serverIdentityKey; ///< The Ed25519 identity key of the party's server.
        QString userId;               ///< The party's id on that server, as a decimal.
    };

    /**
     * @class DmMessageCrypto
     * @brief Seals and opens one direct message under one ratchet message key.
     */
    class DmMessageCrypto {
    public:
        /**
         * @struct Encrypted
         * @brief One sealed message, as it travels.
         */
        struct Encrypted {
            QByteArray ciphertext; ///< The sealed text, including its authentication tag.
            QByteArray nonce;      ///< The random nonce it was sealed with.
        };

        /**
         * @brief Encrypts one message under a key that is never reused.
         * @param messageKey The message key from DmRatchet.
         * @param plaintext The text to seal.
         * @param from The sender, bound in as associated data.
         * @param to The recipient, bound in as associated data.
         * @param timestampMs The send time, bound in as associated data.
         * @param header The ratchet header, bound in as associated data.
         * @return The ciphertext and the nonce used.
         */
        static Encrypted encrypt(const QByteArray& messageKey, const QString& plaintext,
                                  const DmAddress& from, const DmAddress& to, qint64 timestampMs,
                                  const DmRatchet::Header& header);

        /**
         * @brief Decrypts and authenticates a received message.
         * @param messageKey The message key from DmRatchet.
         * @param ciphertext The sealed text.
         * @param nonce The nonce it was sealed with.
         * @param from The claimed sender.
         * @param to The claimed recipient.
         * @param timestampMs The claimed send time.
         * @param header The ratchet header that arrived with it.
         * @return The recovered plaintext.
         * @throws std::runtime_error on a wrong key, tampered ciphertext, or
         *         associated data that does not match what is claimed.
         */
        static QString decrypt(const QByteArray& messageKey, const QByteArray& ciphertext, const QByteArray& nonce,
                                const DmAddress& from, const DmAddress& to, qint64 timestampMs,
                                const DmRatchet::Header& header);

    private:
        /**
         * @brief Builds the AEAD associated data both sides must agree on.
         * @param from The sender.
         * @param to The recipient.
         * @param timestampMs The send time.
         * @param header The ratchet header.
         * @return A domain tag, then both parties' server key and id, timestampMs
         *         and the header's three fields, each framed with its length.
         * @throws std::runtime_error when a party has no server key or id.
         */
        static QByteArray buildAssociatedData(const DmAddress& from, const DmAddress& to, qint64 timestampMs,
                                               const DmRatchet::Header& header);
    };

}
