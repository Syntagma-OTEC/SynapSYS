#include "DmMessageCrypto.h"

#include "src/network/SecureProtocol.h"

#include <sodium.h>

#include <stdexcept>

namespace synapsys::crypto {

DmMessageCrypto::Encrypted DmMessageCrypto::encrypt(const QByteArray& messageKey, const QString& plaintext,
                          const QString& fromUserId, const QString& toUserId, qint64 timestampMs,
                          const DmRatchet::Header& header)
{
    QByteArray plain = plaintext.toUtf8();
    QByteArray ad = buildAssociatedData(fromUserId, toUserId, timestampMs, header);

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
        reinterpret_cast<const unsigned char*>(messageKey.constData())
    );
    result.ciphertext.resize(static_cast<int>(cipherLen));

    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
    return result;
}

QString DmMessageCrypto::decrypt(const QByteArray& messageKey, const QByteArray& ciphertext, const QByteArray& nonce,
                        const QString& fromUserId, const QString& toUserId, qint64 timestampMs,
                        const DmRatchet::Header& header)
{
    QByteArray ad = buildAssociatedData(fromUserId, toUserId, timestampMs, header);

    QByteArray plain(ciphertext.size(), 0);
    unsigned long long plainLen = 0;

    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            reinterpret_cast<unsigned char*>(plain.data()), &plainLen,
            nullptr,
            reinterpret_cast<const unsigned char*>(ciphertext.constData()), ciphertext.size(),
            reinterpret_cast<const unsigned char*>(ad.constData()), ad.size(),
            reinterpret_cast<const unsigned char*>(nonce.constData()),
            reinterpret_cast<const unsigned char*>(messageKey.constData())
        ) != 0) {
        throw std::runtime_error("Failed to decrypt DM message: wrong message key, tampered ciphertext, or altered header");
    }

    plain.resize(static_cast<int>(plainLen));
    const QString text = QString::fromUtf8(plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
    return text;
}

QByteArray DmMessageCrypto::buildAssociatedData(const QString& fromUserId, const QString& toUserId, qint64 timestampMs,
                                                 const DmRatchet::Header& header) {
    // Under a domain of its own, and every field framed with its length:
    // run together, "12" + "34" and "1" + "234" were the same bytes.
    QByteArray ad("SynapSYS-DM-v2", 15);   // with its terminating zero
    network::appendFramed(ad, fromUserId.toUtf8());
    network::appendFramed(ad, toUserId.toUtf8());
    network::appendFramed(ad, QByteArray::number(timestampMs));
    network::appendFramed(ad, header.ratchetPublicKey);
    network::appendFramed(ad, QByteArray::number(header.previousChainLength));
    network::appendFramed(ad, QByteArray::number(header.messageNumber));
    return ad;
}

} // namespace synapsys::crypto
