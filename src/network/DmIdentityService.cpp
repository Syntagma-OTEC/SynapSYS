#include "DmIdentityService.h"

#include "LocalVault.h"

#include <sodium.h>

#include <QFile>
#include <QJsonObject>
#include <stdexcept>

namespace synapsys::network {

DmIdentityService::Identity DmIdentityService::load(const QString& accountId, const QByteArray& masterKey) {
    if (!QFile::exists(pathFor(accountId)))
        throw std::runtime_error("No DM identity found for this account");

    const QJsonObject obj = LocalVault::readJson(pathFor(accountId));

    // Plaintext layout inside the sealed blob: dhPrivateKey || signPrivateKey
    const int plainLen = crypto_box_SECRETKEYBYTES + crypto_sign_SECRETKEYBYTES;

    QByteArray plain = LocalVault::open(masterKey, obj);
    if (plain.size() != plainLen) {
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        throw std::runtime_error("Corrupted DM identity file (bad plaintext size)");
    }

    QByteArray dhPrivateKey   = plain.left(crypto_box_SECRETKEYBYTES);
    QByteArray signPrivateKey = plain.mid(crypto_box_SECRETKEYBYTES);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    // The public halves come from the sealed private keys, not from the
    // file's clear text, which anyone able to write the file could change.
    QByteArray dhPublicKey(crypto_box_PUBLICKEYBYTES, 0);
    QByteArray signPublicKey(crypto_sign_PUBLICKEYBYTES, 0);
    crypto_scalarmult_base(reinterpret_cast<unsigned char*>(dhPublicKey.data()),
                           reinterpret_cast<const unsigned char*>(dhPrivateKey.constData()));
    crypto_sign_ed25519_sk_to_pk(reinterpret_cast<unsigned char*>(signPublicKey.data()),
                                 reinterpret_cast<const unsigned char*>(signPrivateKey.constData()));

    // And a file whose clear copies say otherwise has been tampered with.
    const QByteArray storedDh   = QByteArray::fromBase64(obj["dhPublicKey"].toString().toLatin1());
    const QByteArray storedSign = QByteArray::fromBase64(obj["signPublicKey"].toString().toLatin1());
    if (storedDh != dhPublicKey || storedSign != signPublicKey) {
        sodium_memzero(dhPrivateKey.data(), static_cast<size_t>(dhPrivateKey.size()));
        sodium_memzero(signPrivateKey.data(), static_cast<size_t>(signPrivateKey.size()));
        throw std::runtime_error("DM identity file's public keys do not match its private keys");
    }

    return Identity{dhPublicKey, dhPrivateKey, signPublicKey, signPrivateKey};
}

bool DmIdentityService::exists(const QString& accountId) {
    return QFile::exists(pathFor(accountId));
}

DmIdentityService::Identity DmIdentityService::generateAndStore(const QString& accountId, const QByteArray& masterKey) {
    QByteArray dhPublicKey(crypto_box_PUBLICKEYBYTES, 0);
    QByteArray dhPrivateKey(crypto_box_SECRETKEYBYTES, 0);
    crypto_box_keypair(
        reinterpret_cast<unsigned char*>(dhPublicKey.data()),
        reinterpret_cast<unsigned char*>(dhPrivateKey.data())
    );

    QByteArray signPublicKey(crypto_sign_PUBLICKEYBYTES, 0);
    QByteArray signPrivateKey(crypto_sign_SECRETKEYBYTES, 0);
    crypto_sign_keypair(
        reinterpret_cast<unsigned char*>(signPublicKey.data()),
        reinterpret_cast<unsigned char*>(signPrivateKey.data())
    );

    QByteArray plain = dhPrivateKey + signPrivateKey;
    QJsonObject obj = LocalVault::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    obj["dhPublicKey"]   = QString::fromLatin1(dhPublicKey.toBase64());
    obj["signPublicKey"] = QString::fromLatin1(signPublicKey.toBase64());

    LocalVault::writeJsonAtomically(pathFor(accountId), obj);

    return Identity{dhPublicKey, dhPrivateKey, signPublicKey, signPrivateKey};
}

void DmIdentityService::remove(const QString& accountId) {
    QFile::remove(pathFor(accountId));
}

// --- Paths ---

QString DmIdentityService::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("dm_identity_"), accountId);
}

} // namespace synapsys::network
