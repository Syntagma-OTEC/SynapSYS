#include "PrekeyService.h"

#include "LocalVault.h"

#include <sodium.h>

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <stdexcept>

namespace synapsys::network {

PrekeyService::SignedPrekey PrekeyService::generateSignedPrekey(const QByteArray& identitySignPrivateKey) {
    SignedPrekey spk;
    spk.keyId = QDateTime::currentMSecsSinceEpoch();
    spk.createdAtMs = spk.keyId;

    QByteArray pub(crypto_box_PUBLICKEYBYTES, 0);
    QByteArray priv(crypto_box_SECRETKEYBYTES, 0);
    crypto_box_keypair(
        reinterpret_cast<unsigned char *>(pub.data()),
        reinterpret_cast<unsigned char *>(priv.data())
    );
    spk.publicKey = pub;
    spk.privateKey = priv;

    QByteArray sig(crypto_sign_BYTES, 0);
    crypto_sign_detached(
        reinterpret_cast<unsigned char *>(sig.data()), nullptr,
        reinterpret_cast<const unsigned char *>(pub.constData()), pub.size(),
        reinterpret_cast<const unsigned char *>(identitySignPrivateKey.constData())
    );
    spk.signature = sig;

    return spk;
}

QVector<PrekeyService::OneTimePrekey> PrekeyService::generateOneTimePrekeys(int count) {
    QVector<OneTimePrekey> batch;
    batch.reserve(count);

    qint64 baseId = reserveKeyIdBlock(count);
    for (int i = 0; i < count; ++i) {
        OneTimePrekey opk;
        opk.keyId = baseId + i;

        QByteArray pub(crypto_box_PUBLICKEYBYTES, 0);
        QByteArray priv(crypto_box_SECRETKEYBYTES, 0);
        crypto_box_keypair(
            reinterpret_cast<unsigned char *>(pub.data()),
            reinterpret_cast<unsigned char *>(priv.data())
        );
        opk.publicKey = pub;
        opk.privateKey = priv;
        batch.push_back(opk);
    }
    return batch;
}

bool PrekeyService::exists(const QString& accountId) {
    return QFile::exists(pathFor(accountId));
}

PrekeyService::PrekeyBundle PrekeyService::load(const QString& accountId, const QByteArray& masterKey) {
    if (!QFile::exists(pathFor(accountId)))
        throw std::runtime_error("No prekey store found for this account");

    const QJsonObject obj = LocalVault::readJson(pathFor(accountId));

    QByteArray plain = LocalVault::open(masterKey, obj);
    QJsonObject plainObj = QJsonDocument::fromJson(plain).object();
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    PrekeyBundle bundle;
    bundle.currentSpk = spkFromJson(plainObj["currentSpk"].toObject());
    if (plainObj.contains("previousSpk"))
        bundle.previousSpk = spkFromJson(plainObj["previousSpk"].toObject());

    for (const QJsonValue& v : plainObj["oneTimePrekeys"].toArray())
        bundle.oneTimePrekeys.push_back(opkFromJson(v.toObject()));

    return bundle;
}

void PrekeyService::store(const QString& accountId, const QByteArray& masterKey, const PrekeyBundle& bundle) {
    QJsonObject plainObj;
    plainObj["currentSpk"] = spkToJson(bundle.currentSpk);
    if (!bundle.previousSpk.publicKey.isEmpty())
        plainObj["previousSpk"] = spkToJson(bundle.previousSpk);

    QJsonArray opkArr;
    for (const OneTimePrekey& opk : bundle.oneTimePrekeys)
        opkArr.push_back(opkToJson(opk));
    plainObj["oneTimePrekeys"] = opkArr;

    QByteArray plain = QJsonDocument(plainObj).toJson(QJsonDocument::Compact);

    const QJsonObject obj = LocalVault::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    LocalVault::writeJsonAtomically(pathFor(accountId), obj);
}

void PrekeyService::consumeOneTimePrekey(PrekeyBundle& bundle, qint64 keyId) {
    for (int i = 0; i < bundle.oneTimePrekeys.size(); ++i) {
        if (bundle.oneTimePrekeys[i].keyId == keyId) {
            bundle.oneTimePrekeys.remove(i);
            return;
        }
    }
}

bool PrekeyService::needsRotation(const SignedPrekey& current) {
    return QDateTime::currentMSecsSinceEpoch() - current.createdAtMs >= kSpkRotationMs;
}

// ---------------------------------------------------------------------------
// Paths and key-id allocation
// ---------------------------------------------------------------------------

QString PrekeyService::pathFor(const QString& accountId) {
    return LocalVault::dataDir() + "/dm_prekeys_" + accountId + ".json";
}

qint64 PrekeyService::reserveKeyIdBlock(int count) {
    static qint64 cursor = 0;
    const qint64 base = qMax(cursor, QDateTime::currentMSecsSinceEpoch());
    cursor = base + count;
    return base;
}

// ---------------------------------------------------------------------------
// (De)serialization
// ---------------------------------------------------------------------------

QJsonObject PrekeyService::spkToJson(const SignedPrekey& spk) {
    QJsonObject o;
    o["keyId"]      = QString::number(spk.keyId);
    o["publicKey"]  = QString::fromLatin1(spk.publicKey.toBase64());
    o["privateKey"] = QString::fromLatin1(spk.privateKey.toBase64());
    o["signature"]  = QString::fromLatin1(spk.signature.toBase64());
    o["createdAtMs"]= QString::number(spk.createdAtMs);
    return o;
}

PrekeyService::SignedPrekey PrekeyService::spkFromJson(const QJsonObject& o) {
    SignedPrekey spk;
    spk.keyId       = o["keyId"].toString().toLongLong();
    spk.publicKey   = QByteArray::fromBase64(o["publicKey"].toString().toLatin1());
    spk.privateKey  = QByteArray::fromBase64(o["privateKey"].toString().toLatin1());
    spk.signature   = QByteArray::fromBase64(o["signature"].toString().toLatin1());
    spk.createdAtMs = o["createdAtMs"].toString().toLongLong();
    return spk;
}

QJsonObject PrekeyService::opkToJson(const OneTimePrekey& opk) {
    QJsonObject o;
    o["keyId"]      = QString::number(opk.keyId);
    o["publicKey"]  = QString::fromLatin1(opk.publicKey.toBase64());
    o["privateKey"] = QString::fromLatin1(opk.privateKey.toBase64());
    return o;
}

PrekeyService::OneTimePrekey PrekeyService::opkFromJson(const QJsonObject& o) {
    OneTimePrekey opk;
    opk.keyId      = o["keyId"].toString().toLongLong();
    opk.publicKey  = QByteArray::fromBase64(o["publicKey"].toString().toLatin1());
    opk.privateKey = QByteArray::fromBase64(o["privateKey"].toString().toLatin1());
    return opk;
}

} // namespace synapsys::network
