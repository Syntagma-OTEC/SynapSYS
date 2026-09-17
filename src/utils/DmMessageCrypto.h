/**
* @file DmMessageCrypto.h
 * @brief AEAD envelope for a single direct message.
 * @author SashexSRB
 *
 * XChaCha20-Poly1305 over the X3DH session key, with sender/recipient/timestamp
 * bound in as associated data so a relayed ciphertext cannot be replayed into a
 * different conversation or re-dated.
 */

#pragma once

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

        /** @brief Encrypts @p plaintext under @p sessionKey with a fresh random nonce. */
        static Encrypted encrypt(const QByteArray& sessionKey, const QString& plaintext,
                                  const QString& fromUserId, const QString& toUserId, qint64 timestampMs);

        /**
         * @brief Decrypts and authenticates a received message.
         * @throws std::runtime_error on a wrong session key, tampered ciphertext,
         *         or associated data that doesn't match the claimed sender/recipient/time.
         */
        static QString decrypt(const QByteArray& sessionKey, const QByteArray& ciphertext, const QByteArray& nonce,
                                const QString& fromUserId, const QString& toUserId, qint64 timestampMs);

    private:
        /** @brief fromUserId || toUserId || timestampMs, the AEAD associated data. */
        static QByteArray buildAssociatedData(const QString& fromUserId, const QString& toUserId, qint64 timestampMs);
    };

}
