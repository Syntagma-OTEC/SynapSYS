/**
* @file DmMessageCrypto.h
 * @brief AEAD envelope for a single direct message.
 * @author SashexSRB
 *
 * XChaCha20-Poly1305 over a single message key taken from DmRatchet, with
 * sender, recipient, timestamp and the ratchet header bound in as associated
 * data - so a relayed ciphertext cannot be replayed into a different
 * conversation, re-dated, or renumbered into a different position in the chain.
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

    class DmMessageCrypto {
    public:
        struct Encrypted {
            QByteArray ciphertext;
            QByteArray nonce;
        };

        /** @brief Encrypts @p plaintext under a one-shot @p messageKey with a fresh random nonce. */
        static Encrypted encrypt(const QByteArray& messageKey, const QString& plaintext,
                                  const QString& fromUserId, const QString& toUserId, qint64 timestampMs,
                                  const DmRatchet::Header& header);

        /**
         * @brief Decrypts and authenticates a received message.
         * @throws std::runtime_error on a wrong session key, tampered ciphertext,
         *         or associated data that doesn't match the claimed sender/recipient/time.
         */
        static QString decrypt(const QByteArray& messageKey, const QByteArray& ciphertext, const QByteArray& nonce,
                                const QString& fromUserId, const QString& toUserId, qint64 timestampMs,
                                const DmRatchet::Header& header);

    private:
        /** @brief fromUserId || toUserId || timestampMs || header, the AEAD associated data. */
        static QByteArray buildAssociatedData(const QString& fromUserId, const QString& toUserId, qint64 timestampMs,
                                               const DmRatchet::Header& header);
    };

}
