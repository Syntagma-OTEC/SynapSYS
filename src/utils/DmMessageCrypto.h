#pragma once

#include <sodium.h>
#include <QByteArray>
#include <stdexcept>

namespace synapsys::crypto {

    class DmMessageCrypto {
    public:
        struct Encrypted {
            QByteArray ciphertext;
            QByteArray nonce;
        };

        static Encrypted encrypt(const QByteArray& sessionKey, const QString& plaintext,
                                  const QString& fromUserId, const QString& toUserId, qint64 timestampMs) {
            QByteArray plain = plaintext.toUtf8();
            QByteArray ad = buildAssociatedData(fromUserId, toUserId, timestampMs);

            Encrypted result;
            result.nonce = QByteArray(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, 0);
            randombytes_buf(result.nonce.data(), result.nonce.size());

            result.ciphertext.resize(plain.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
            unsigned long long cipherLen = 0;

            crypto_aead_xchacha20poly1305_ietf_encrypt(
                reinterpret_cast<unsigned char*>(result.ciphertext.data()), &cipherLen,
                reinterpret_cast<const unsigned char*>(plain.constData()), plain.size(),
                reinterpret_cast<const unsigned char*>(ad.constData()), ad.size(),
                nullptr,
                reinterpret_cast<const unsigned char*>(result.nonce.constData()),
                reinterpret_cast<const unsigned char*>(sessionKey.constData())
            );
            result.ciphertext.resize(static_cast<int>(cipherLen));
            return result;
        }

        static QString decrypt(const QByteArray& sessionKey, const QByteArray& ciphertext, const QByteArray& nonce,
                                const QString& fromUserId, const QString& toUserId, qint64 timestampMs) {
            QByteArray ad = buildAssociatedData(fromUserId, toUserId, timestampMs);

            QByteArray plain(ciphertext.size(), 0);
            unsigned long long plainLen = 0;

            if (crypto_aead_xchacha20poly1305_ietf_decrypt(
                    reinterpret_cast<unsigned char*>(plain.data()), &plainLen,
                    nullptr,
                    reinterpret_cast<const unsigned char*>(ciphertext.constData()), ciphertext.size(),
                    reinterpret_cast<const unsigned char*>(ad.constData()), ad.size(),
                    reinterpret_cast<const unsigned char*>(nonce.constData()),
                    reinterpret_cast<const unsigned char*>(sessionKey.constData())
                ) != 0) {
                throw std::runtime_error("Failed to decrypt DM message — wrong session key or tampered ciphertext");
            }
            plain.resize(static_cast<int>(plainLen));
            return QString::fromUtf8(plain);
        }

    private:
        static QByteArray buildAssociatedData(const QString& fromUserId, const QString& toUserId, qint64 timestampMs) {
            QByteArray ad;
            ad += fromUserId.toUtf8();
            ad += toUserId.toUtf8();
            ad += QByteArray::number(timestampMs);
            return ad;
        }
    };

}