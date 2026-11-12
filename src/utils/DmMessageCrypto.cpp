#include "DmMessageCrypto.h"

#include "src/network/SecureProtocol.h"

#include <sodium.h>

#include <QRegularExpression>

#include <stdexcept>

namespace synapsys::crypto {

namespace {
    /** @brief Whether @p id is an account id as a server writes it: decimal, canonical, not zero. */
    bool isAccountId(const QString& id) {
        bool ok = false;
        const qulonglong value = id.toULongLong(&ok);
        return ok && value != 0 && QString::number(value) == id;
    }

    /** @brief Whether @p id is a device id: 32 lower-case hex digits. */
    bool isDeviceId(const QString& id) {
        static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
        return shape.match(id).hasMatch();
    }

    void requireParty(const DmAddress& party, bool withDevice) {
        // Without its server a party is not one person: refused rather than sealed loosely.
        if (party.serverIdentityKey.size() != crypto_sign_PUBLICKEYBYTES || !isAccountId(party.userId))
            throw std::runtime_error("A DM party has no server key or id");
        if (withDevice && !isDeviceId(party.deviceId))
            throw std::runtime_error("A DM party has no device id");
    }

    DmMessageCrypto::Encrypted aeadSeal(const QByteArray& key, const QByteArray& plain, const QByteArray& ad) {
        DmMessageCrypto::Encrypted out;
        out.nonce = QByteArray(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, 0);
        randombytes_buf(out.nonce.data(), static_cast<size_t>(out.nonce.size()));

        out.ciphertext.resize(plain.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
        unsigned long long cipherLen = 0;
        crypto_aead_xchacha20poly1305_ietf_encrypt(
            reinterpret_cast<unsigned char*>(out.ciphertext.data()), &cipherLen,
            reinterpret_cast<const unsigned char*>(plain.constData()), static_cast<unsigned long long>(plain.size()),
            reinterpret_cast<const unsigned char*>(ad.constData()), static_cast<unsigned long long>(ad.size()),
            nullptr,
            reinterpret_cast<const unsigned char*>(out.nonce.constData()),
            reinterpret_cast<const unsigned char*>(key.constData()));
        out.ciphertext.resize(static_cast<int>(cipherLen));
        return out;
    }

    QByteArray aeadOpen(const QByteArray& key, const DmMessageCrypto::Encrypted& sealed, const QByteArray& ad,
                        const char* what) {
        if (key.size() != crypto_aead_xchacha20poly1305_ietf_KEYBYTES
            || sealed.nonce.size() != crypto_aead_xchacha20poly1305_ietf_NPUBBYTES
            || sealed.ciphertext.size() < static_cast<int>(crypto_aead_xchacha20poly1305_ietf_ABYTES))
            throw std::runtime_error(what);

        QByteArray plain(sealed.ciphertext.size(), 0);
        unsigned long long plainLen = 0;
        if (crypto_aead_xchacha20poly1305_ietf_decrypt(
                reinterpret_cast<unsigned char*>(plain.data()), &plainLen, nullptr,
                reinterpret_cast<const unsigned char*>(sealed.ciphertext.constData()),
                static_cast<unsigned long long>(sealed.ciphertext.size()),
                reinterpret_cast<const unsigned char*>(ad.constData()), static_cast<unsigned long long>(ad.size()),
                reinterpret_cast<const unsigned char*>(sealed.nonce.constData()),
                reinterpret_cast<const unsigned char*>(key.constData())) != 0) {
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
            throw std::runtime_error(what);
        }
        plain.resize(static_cast<int>(plainLen));
        return plain;
    }
}

DmMessageCrypto::Encrypted DmMessageCrypto::sealBody(const QString& plaintext, const DmAddress& from,
                                                     const DmAddress& conversationPeer, qint64 timestampMs,
                                                     QByteArray& bodyKey) {
    const QByteArray ad = bodyAssociatedData(from, conversationPeer, timestampMs);

    QByteArray plain = plaintext.toUtf8();
    if (plain.size() + static_cast<int>(crypto_aead_xchacha20poly1305_ietf_ABYTES) > kMaxBodyBytes) {
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        throw std::runtime_error("DM body too large");
    }

    // A key for this message alone: what is sealed for each device is this.
    QByteArray key(kBodyKeyBytes, 0);
    randombytes_buf(key.data(), static_cast<size_t>(key.size()));

    Encrypted out = aeadSeal(key, plain, ad);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    if (!bodyKey.isEmpty()) sodium_memzero(bodyKey.data(), static_cast<size_t>(bodyKey.size()));
    bodyKey = key;
    sodium_memzero(key.data(), static_cast<size_t>(key.size()));
    return out;
}

QString DmMessageCrypto::openBody(const QByteArray& bodyKey, const Encrypted& body, const DmAddress& from,
                                  const DmAddress& conversationPeer, qint64 timestampMs) {
    if (body.ciphertext.size() > kMaxBodyBytes) throw std::runtime_error("DM body too large");

    const QByteArray ad = bodyAssociatedData(from, conversationPeer, timestampMs);
    QByteArray plain = aeadOpen(bodyKey, body, ad,
                                "Failed to open DM body: wrong key, tampered body, or other parties or time");
    const QString text = QString::fromUtf8(plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
    return text;
}

DmMessageCrypto::Encrypted DmMessageCrypto::sealKey(const QByteArray& messageKey, const QByteArray& bodyKey,
                                                    const DmAddress& fromDevice, const DmAddress& toDevice,
                                                    qint64 timestampMs, const DmRatchet::Header& header,
                                                    const Encrypted& body) {
    if (messageKey.size() != crypto_aead_xchacha20poly1305_ietf_KEYBYTES || bodyKey.size() != kBodyKeyBytes)
        throw std::runtime_error("DM key envelope: key of the wrong size");

    const QByteArray ad = keyAssociatedData(fromDevice, toDevice, timestampMs, header, body);
    return aeadSeal(messageKey, bodyKey, ad);
}

QByteArray DmMessageCrypto::openKey(const QByteArray& messageKey, const Encrypted& envelope,
                                    const DmAddress& fromDevice, const DmAddress& toDevice, qint64 timestampMs,
                                    const DmRatchet::Header& header, const Encrypted& body) {
    const QByteArray ad = keyAssociatedData(fromDevice, toDevice, timestampMs, header, body);
    QByteArray key = aeadOpen(messageKey, envelope, ad,
                              "Failed to open DM key: wrong message key, tampered header or body, or another device");
    if (key.size() != kBodyKeyBytes) {
        sodium_memzero(key.data(), static_cast<size_t>(key.size()));
        throw std::runtime_error("DM key envelope holds no body key");
    }
    return key;
}

QByteArray DmMessageCrypto::bodyAssociatedData(const DmAddress& from, const DmAddress& to, qint64 timestampMs) {
    requireParty(from, false);
    requireParty(to, false);

    // Under a domain of its own, and every field framed with its length:
    // run together, "12" + "34" and "1" + "234" were the same bytes.
    QByteArray ad("SynapSYS-DM-body-v1", 20);   // with its terminating zero
    network::appendFramed(ad, from.serverIdentityKey);
    network::appendFramed(ad, from.userId.toUtf8());
    network::appendFramed(ad, to.serverIdentityKey);
    network::appendFramed(ad, to.userId.toUtf8());
    network::appendFramed(ad, QByteArray::number(timestampMs));
    return ad;
}

QByteArray DmMessageCrypto::keyAssociatedData(const DmAddress& from, const DmAddress& to, qint64 timestampMs,
                                              const DmRatchet::Header& header, const Encrypted& body) {
    requireParty(from, true);
    requireParty(to, true);

    // The body it goes with, by its hash: the same key envelope cannot open another body.
    QByteArray bodyHash(crypto_generichash_BYTES, 0);
    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, static_cast<size_t>(bodyHash.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(body.nonce.constData()),
                              static_cast<unsigned long long>(body.nonce.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(body.ciphertext.constData()),
                              static_cast<unsigned long long>(body.ciphertext.size()));
    crypto_generichash_final(&state, reinterpret_cast<unsigned char*>(bodyHash.data()),
                             static_cast<size_t>(bodyHash.size()));

    QByteArray ad("SynapSYS-DM-v4", 15);   // with its terminating zero
    network::appendFramed(ad, from.serverIdentityKey);
    network::appendFramed(ad, from.userId.toUtf8());
    network::appendFramed(ad, from.deviceId.toLatin1());
    network::appendFramed(ad, to.serverIdentityKey);
    network::appendFramed(ad, to.userId.toUtf8());
    network::appendFramed(ad, to.deviceId.toLatin1());
    network::appendFramed(ad, QByteArray::number(timestampMs));
    network::appendFramed(ad, header.ratchetPublicKey);
    network::appendFramed(ad, QByteArray::number(header.previousChainLength));
    network::appendFramed(ad, QByteArray::number(header.messageNumber));
    network::appendFramed(ad, bodyHash);
    return ad;
}

} // namespace synapsys::crypto
