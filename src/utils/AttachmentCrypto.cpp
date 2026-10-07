#include "AttachmentCrypto.h"

#include <sodium.h>

namespace synapsys::crypto {

AttachmentCrypto::Sealed AttachmentCrypto::seal(const QByteArray& plain) {
    Sealed out;
    out.key.resize(crypto_aead_xchacha20poly1305_ietf_KEYBYTES);
    crypto_aead_xchacha20poly1305_ietf_keygen(reinterpret_cast<unsigned char*>(out.key.data()));

    out.blob.resize(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES + plain.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
    auto* nonce = reinterpret_cast<unsigned char*>(out.blob.data());
    randombytes_buf(nonce, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);

    unsigned long long written = 0;
    crypto_aead_xchacha20poly1305_ietf_encrypt(
        nonce + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, &written,
        reinterpret_cast<const unsigned char*>(plain.constData()), static_cast<unsigned long long>(plain.size()),
        nullptr, 0, nullptr, nonce,
        reinterpret_cast<const unsigned char*>(out.key.constData()));
    out.blob.resize(static_cast<qsizetype>(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES + written));
    return out;
}

QByteArray AttachmentCrypto::open(const QByteArray& blob, const QByteArray& key) {
    if (key.size() != crypto_aead_xchacha20poly1305_ietf_KEYBYTES) return {};
    if (blob.size() < kOverhead) return {};

    const auto* nonce = reinterpret_cast<const unsigned char*>(blob.constData());
    QByteArray plain(blob.size() - kOverhead, Qt::Uninitialized);
    unsigned long long written = 0;

    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            reinterpret_cast<unsigned char*>(plain.data()), &written, nullptr,
            nonce + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES,
            static_cast<unsigned long long>(blob.size() - crypto_aead_xchacha20poly1305_ietf_NPUBBYTES),
            nullptr, 0, nonce, reinterpret_cast<const unsigned char*>(key.constData())) != 0)
        return {};

    plain.resize(static_cast<qsizetype>(written));
    return plain;
}

}
