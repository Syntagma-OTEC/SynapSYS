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

    QByteArray dhPublicKey   = QByteArray::fromBase64(obj["dhPublicKey"].toString().toLatin1());
    QByteArray signPublicKey = QByteArray::fromBase64(obj["signPublicKey"].toString().toLatin1());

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

// ---------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------

QString DmIdentityService::pathFor(const QString& accountId) {
    return LocalVault::dataDir() + "/dm_identity_" + accountId + ".json";
}

} // namespace synapsys::network
