#include "SyncCrypto.h"
#include "src/crypto/SecretWipe.h"

#include "src/shared/SecureProtocol.h"

#include <sodium.h>

#include <QtEndian>

namespace synapsys::network {

namespace {

    QByteArray bigEndian32(quint32 value) {
        const quint32 be = qToBigEndian(value);
        return QByteArray(reinterpret_cast<const char*>(&be), sizeof(be));
    }

    /** @brief label || framed(low) || framed(high), the pair's ids in byte order; empty for equal ids. */
    QByteArray pairMessage(const char* label, const QString& deviceA, const QString& deviceB,
                           bool* aIsLow = nullptr) {
        const QByteArray a = deviceA.toLatin1();
        const QByteArray b = deviceB.toLatin1();
        if (a.isEmpty() || b.isEmpty() || a == b) return {};

        const bool aLow = a < b;
        QByteArray message(label);
        appendFramed(message, aLow ? a : b);
        appendFramed(message, aLow ? b : a);
        if (aIsLow) *aIsLow = aLow;
        return message;
    }
}

bool SyncCrypto::isKind(int kind) {
    return kind >= static_cast<int>(Kind::Item) && kind <= static_cast<int>(Kind::Tombstone);
}

QByteArray SyncCrypto::keyedHash(const QByteArray& key, const QByteArray& message) {
    if (key.size() != kKeyBytes) return {};

    QByteArray out(kKeyBytes, 0);
    crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()),
                       reinterpret_cast<const unsigned char*>(message.constData()),
                       static_cast<unsigned long long>(message.size()),
                       reinterpret_cast<const unsigned char*>(key.constData()), static_cast<size_t>(key.size()));
    return out;
}

QByteArray SyncCrypto::hash(const QByteArray& bytes) {
    QByteArray out(kKeyBytes, 0);
    crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()),
                       reinterpret_cast<const unsigned char*>(bytes.constData()),
                       static_cast<unsigned long long>(bytes.size()), nullptr, 0);
    return out;
}

QByteArray SyncCrypto::sealKey(const QByteArray& sk) {
    return keyedHash(sk, QByteArrayLiteral("SynapSYS/sync/seal/v1"));
}

QByteArray SyncCrypto::tagKey(const QByteArray& sk) {
    return keyedHash(sk, QByteArrayLiteral("SynapSYS/sync/tag/v1"));
}

QByteArray SyncCrypto::peerKey(const QByteArray& sk, const QString& deviceA, const QByteArray& nonceA,
                               const QString& deviceB, const QByteArray& nonceB) {
    bool aLow = true;
    QByteArray message = pairMessage("SynapSYS/sync/peer/v1", deviceA, deviceB, &aLow);
    if (message.isEmpty()) return {};

    // Each nonce goes with its device, in the ids' order.
    appendFramed(message, aLow ? nonceA : nonceB);
    appendFramed(message, aLow ? nonceB : nonceA);
    return keyedHash(sk, message);
}

QByteArray SyncCrypto::peerAuthKey(const QByteArray& sk, const QString& deviceA, const QString& deviceB) {
    const QByteArray message = pairMessage("SynapSYS/sync/peer/auth/v1", deviceA, deviceB);
    if (message.isEmpty()) return {};
    return keyedHash(sk, message);
}

QByteArray SyncCrypto::tag(const QByteArray& tagKey, const QString& itemKey) {
    if (itemKey.isEmpty()) return {};
    return keyedHash(tagKey, itemKey.toUtf8());
}

QByteArray SyncCrypto::associatedData(const Envelope& env) {
    QByteArray ad = QByteArrayLiteral("SynapSYS/sync/entry/v1");
    appendFramed(ad, env.serverKey);
    appendFramed(ad, QByteArray::number(env.userId));
    appendFramed(ad, bigEndian32(env.skv));
    appendFramed(ad, env.tag);
    appendFramed(ad, QByteArray(1, static_cast<char>(env.kind)));
    return ad;
}

int SyncCrypto::bucketFor(qint64 plainBytes) {
    if (plainBytes < 0 || plainBytes > kMaxPlainBytes) return 0;

    for (int bucket : kBuckets)
        if (plainBytes + 1 <= bucket) return bucket;
    return 0;
}

qint64 SyncCrypto::sealedSize(qint64 plainBytes) {
    const int bucket = bucketFor(plainBytes);
    return bucket == 0 ? 0 : static_cast<qint64>(bucket) + kOverheadBytes;
}

bool SyncCrypto::isSealedSize(qint64 blobBytes) {
    for (int bucket : kBuckets)
        if (blobBytes == static_cast<qint64>(bucket) + kOverheadBytes) return true;
    return false;
}

QByteArray SyncCrypto::seal(const QByteArray& sk, const Envelope& env, const QByteArray& plain) {
    const int bucket = bucketFor(plain.size());
    if (bucket == 0 || env.tag.size() != kTagBytes || !isKind(static_cast<int>(env.kind))) return {};

    QByteArray key = sealKey(sk);
    if (key.isEmpty()) return {};

    // Padded to the bucket, inside the seal.
    QByteArray padded(bucket, 0);
    memcpy(padded.data(), plain.constData(), static_cast<size_t>(plain.size()));
    size_t paddedLen = 0;
    if (sodium_pad(&paddedLen, reinterpret_cast<unsigned char*>(padded.data()), static_cast<size_t>(plain.size()),
                   static_cast<size_t>(bucket), static_cast<size_t>(bucket)) != 0
        || paddedLen != static_cast<size_t>(bucket)) {
        synapsys::crypto::wipeOwned(padded);
        synapsys::crypto::wipeOwned(key);
        return {};
    }

    // nonce || ciphertext.
    const QByteArray ad = associatedData(env);
    QByteArray out(kNonceBytes + bucket + kMacBytes, 0);
    randombytes_buf(out.data(), kNonceBytes);
    unsigned long long cipherLen = 0;
    crypto_aead_xchacha20poly1305_ietf_encrypt(
        reinterpret_cast<unsigned char*>(out.data() + kNonceBytes), &cipherLen,
        reinterpret_cast<const unsigned char*>(padded.constData()), static_cast<unsigned long long>(padded.size()),
        reinterpret_cast<const unsigned char*>(ad.constData()), static_cast<unsigned long long>(ad.size()),
        nullptr, reinterpret_cast<const unsigned char*>(out.constData()),
        reinterpret_cast<const unsigned char*>(key.constData()));

    synapsys::crypto::wipeOwned(padded);
    synapsys::crypto::wipeOwned(key);
    if (cipherLen != static_cast<unsigned long long>(bucket + kMacBytes)) return {};
    return out;
}

std::optional<QByteArray> SyncCrypto::open(const QByteArray& sk, const Envelope& env, const QByteArray& blob) {
    if (!isSealedSize(blob.size()) || env.tag.size() != kTagBytes || !isKind(static_cast<int>(env.kind)))
        return std::nullopt;

    QByteArray key = sealKey(sk);
    if (key.isEmpty()) return std::nullopt;

    const int bucket = static_cast<int>(blob.size()) - kOverheadBytes;
    const QByteArray ad = associatedData(env);
    QByteArray padded(bucket, 0);
    unsigned long long plainLen = 0;
    const int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(
        reinterpret_cast<unsigned char*>(padded.data()), &plainLen, nullptr,
        reinterpret_cast<const unsigned char*>(blob.constData() + kNonceBytes),
        static_cast<unsigned long long>(blob.size() - kNonceBytes),
        reinterpret_cast<const unsigned char*>(ad.constData()), static_cast<unsigned long long>(ad.size()),
        reinterpret_cast<const unsigned char*>(blob.constData()), reinterpret_cast<const unsigned char*>(key.constData()));
    synapsys::crypto::wipeOwned(key);
    if (rc != 0 || plainLen != static_cast<unsigned long long>(bucket)) {
        synapsys::crypto::wipeOwned(padded);
        return std::nullopt;
    }

    // The padding: the marker within the bucket, zeros after it.
    size_t unpadded = 0;
    if (sodium_unpad(&unpadded, reinterpret_cast<const unsigned char*>(padded.constData()),
                     static_cast<size_t>(bucket), static_cast<size_t>(bucket)) != 0) {
        synapsys::crypto::wipeOwned(padded);
        return std::nullopt;
    }

    QByteArray plain = padded.left(static_cast<int>(unpadded));
    synapsys::crypto::wipeOwned(padded);
    return plain;
}

} // namespace synapsys::network
