#include "DmIdentityService.h"
#include "src/crypto/SecretWipe.h"

#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"

#include <sodium.h>

#include <QFile>
#include <QJsonObject>
#include <stdexcept>

namespace {

    /** @brief Base64 of exactly @p size bytes, or empty. */
    QByteArray strictBytes(const QJsonValue& value, int size) {
        if (!value.isString()) return {};
        auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded) return {};
        if (decoded.decoded.size() != size) {
            synapsys::crypto::wipeOwned(decoded.decoded);
            return {};
        }
        return decoded.decoded;
    }
}

namespace synapsys::network {

DmIdentityService::Identity DmIdentityService::load(const QString& accountId, const QByteArray& masterKey) {
    if (!QFile::exists(pathFor(accountId)))
        throw std::runtime_error("No DM identity found for this account");

    const QJsonObject obj = SealedFiles::readJson(pathFor(accountId));

    // Plaintext layout inside the sealed blob: dhPrivateKey || signPrivateKey
    const int plainLen = crypto_box_SECRETKEYBYTES + crypto_sign_SECRETKEYBYTES;

    QByteArray plain = SealedFiles::open(masterKey, obj);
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
    QJsonObject obj = SealedFiles::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    obj["dhPublicKey"]   = QString::fromLatin1(dhPublicKey.toBase64());
    obj["signPublicKey"] = QString::fromLatin1(signPublicKey.toBase64());

    SealedFiles::writeJsonAtomically(pathFor(accountId), obj);

    return Identity{dhPublicKey, dhPrivateKey, signPublicKey, signPrivateKey};
}

bool DmIdentityService::store(const QString& accountId, const QByteArray& masterKey, const Identity& identity) {
    // Checked as anything that came from elsewhere is: the public halves are made here.
    std::optional<Identity> checked = fromJson(toJson(identity));
    if (!checked || checked->dhPublicKey != identity.dhPublicKey || checked->signPublicKey != identity.signPublicKey) {
        if (checked) wipe(*checked);
        return false;
    }

    QByteArray plain = checked->dhPrivateKey + checked->signPrivateKey;
    QJsonObject obj = SealedFiles::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
    obj["dhPublicKey"]   = QString::fromLatin1(checked->dhPublicKey.toBase64());
    obj["signPublicKey"] = QString::fromLatin1(checked->signPublicKey.toBase64());
    wipe(*checked);

    SealedFiles::writeJsonAtomically(pathFor(accountId), obj);
    return true;
}

QJsonObject DmIdentityService::toJson(const Identity& identity) {
    QJsonObject obj;
    obj["dh"] = QString::fromLatin1(identity.dhPrivateKey.toBase64());
    obj["sign"] = QString::fromLatin1(identity.signPrivateKey.toBase64());
    return obj;
}

std::optional<DmIdentityService::Identity> DmIdentityService::fromJson(const QJsonValue& value) {
    const QJsonObject obj = value.toObject();
    Identity out;
    out.dhPrivateKey = strictBytes(obj.value("dh"), crypto_box_SECRETKEYBYTES);
    out.signPrivateKey = strictBytes(obj.value("sign"), crypto_sign_SECRETKEYBYTES);
    if (out.dhPrivateKey.isEmpty() || out.signPrivateKey.isEmpty()) {
        wipe(out);
        return std::nullopt;
    }

    // The public halves from the private ones; the signing key as its own seed makes it.
    out.dhPublicKey = QByteArray(crypto_box_PUBLICKEYBYTES, 0);
    crypto_scalarmult_base(reinterpret_cast<unsigned char*>(out.dhPublicKey.data()),
                           reinterpret_cast<const unsigned char*>(out.dhPrivateKey.constData()));

    QByteArray seed(crypto_sign_SEEDBYTES, 0);
    QByteArray remade(crypto_sign_SECRETKEYBYTES, 0);
    out.signPublicKey = QByteArray(crypto_sign_PUBLICKEYBYTES, 0);
    crypto_sign_ed25519_sk_to_seed(reinterpret_cast<unsigned char*>(seed.data()),
                                   reinterpret_cast<const unsigned char*>(out.signPrivateKey.constData()));
    crypto_sign_seed_keypair(reinterpret_cast<unsigned char*>(out.signPublicKey.data()),
                             reinterpret_cast<unsigned char*>(remade.data()),
                             reinterpret_cast<const unsigned char*>(seed.constData()));
    const bool same = sodium_memcmp(remade.constData(), out.signPrivateKey.constData(), static_cast<size_t>(remade.size())) == 0;
    synapsys::crypto::wipeOwned(seed);
    synapsys::crypto::wipeOwned(remade);
    if (!same) {
        wipe(out);
        return std::nullopt;
    }
    return out;
}

void DmIdentityService::wipe(Identity& identity) {
    synapsys::crypto::wipeOwned(identity.dhPrivateKey);
    synapsys::crypto::wipeOwned(identity.signPrivateKey);
}

void DmIdentityService::remove(const QString& accountId) {
    QFile::remove(pathFor(accountId));
}

// --- Paths ---

QString DmIdentityService::pathFor(const QString& accountId) {
    return AccountFiles::accountFile(QStringLiteral("dm_identity_"), accountId);
}

} // namespace synapsys::network
