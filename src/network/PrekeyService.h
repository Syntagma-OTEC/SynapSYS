#pragma once

#include <sodium.h>
#include <QByteArray>
#include <QString>
#include <QVector>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <stdexcept>

namespace synapsys::network {
    class PrekeyService {
    public:
        struct SignedPrekey {
            qint64 keyId = 0;
            QByteArray publicKey;
            QByteArray privateKey;
            QByteArray signature;
            qint64 createdAtMs = 0;
        };

        struct OneTimePrekey {
            qint64 keyId = 0;
            QByteArray publicKey;
            QByteArray privateKey;
        };

        struct PrekeyBundle {
            SignedPrekey currentSpk;
            SignedPrekey previousSpk;
            QVector<OneTimePrekey> oneTimePrekeys;
        };

        static constexpr int kOpkBatchSize = 100;
        static constexpr qint64 kSpkRotationMs = 7LL * 24 * 60 * 60 * 1000; // 7 days
        static constexpr qint64 kSpkGraceMs    = 7LL * 24 * 60 * 60 * 1000; // 7 days

        static SignedPrekey generateSignedPrekey(const QByteArray& identitySignPrivateKey) {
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

        static QVector<OneTimePrekey> generateOneTimePrekeys(int count = kOpkBatchSize) {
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

        static bool exists(const QString& accountId) {
            return QFile::exists(pathFor(accountId));
        }

        static PrekeyBundle load(const QString& accountId, const QString& password) {
            QFile f(pathFor(accountId));
            if (!f.exists() || !f.open(QIODevice::ReadOnly))
                throw std::runtime_error("No prekey store found for this account");

            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            f.close();

            QByteArray salt = QByteArray::fromBase64(obj["salt"].toString().toLatin1());
            QByteArray nonce = QByteArray::fromBase64(obj["nonce"].toString().toLatin1());
            QByteArray cipher = QByteArray::fromBase64(obj["cipher"].toString().toLatin1());

            if (salt.size() != crypto_pwhash_SALTBYTES)
                throw std::runtime_error("Corrypted prekey store (bad salt)");

            QByteArray derivedKey = deriveKey(password, salt);

            QByteArray plain(cipher.size() - crypto_secretbox_MACBYTES, 0);
            if (plain.size() <= 0)
                throw std::runtime_error("Corrupted prekey store (bad ciphertext size)");

            if (crypto_secretbox_open_easy(
                reinterpret_cast<unsigned char *>(plain.data()),
                reinterpret_cast<const unsigned char *>(cipher.constData()), cipher.size(),
                reinterpret_cast<const unsigned char *>(nonce.constData()),
                reinterpret_cast<const unsigned char *>(derivedKey.constData())
                ) != 0) {
                sodium_memzero(derivedKey.data(), derivedKey.size());
                throw std::runtime_error("Failed to decrypt prekey store - wrong password or corrupted file.");
            };
            sodium_memzero(derivedKey.data(), derivedKey.size());

            QJsonObject plainObj = QJsonDocument::fromJson(plain).object();
            sodium_memzero(plain.data(), plain.size());

            PrekeyBundle bundle;
            bundle.currentSpk = spkFromJson(plainObj["currentSpk"].toObject());
            if (plainObj.contains("previousSpk"))
                bundle.previousSpk = spkFromJson(plainObj["previousSpk"].toObject());

            for (const QJsonValue& v : plainObj["oneTimePrekeys"].toArray())
                bundle.oneTimePrekeys.push_back(opkFromJson(v.toObject()));

            return bundle;
        }

         static void store(const QString& accountId, const QString& password, const PrekeyBundle& bundle) {
            QJsonObject plainObj;
            plainObj["currentSpk"] = spkToJson(bundle.currentSpk);
            if (!bundle.previousSpk.publicKey.isEmpty())
                plainObj["previousSpk"] = spkToJson(bundle.previousSpk);

            QJsonArray opkArr;
            for (const OneTimePrekey& opk : bundle.oneTimePrekeys)
                opkArr.push_back(opkToJson(opk));
            plainObj["oneTimePrekeys"] = opkArr;

            QByteArray plain = QJsonDocument(plainObj).toJson(QJsonDocument::Compact);

            QByteArray salt(crypto_pwhash_SALTBYTES, 0);
            randombytes_buf(salt.data(), salt.size());
            QByteArray derivedKey = deriveKey(password, salt);

            QByteArray nonce(crypto_secretbox_NONCEBYTES, 0);
            randombytes_buf(nonce.data(), nonce.size());

            QByteArray cipher(plain.size() + crypto_secretbox_MACBYTES, 0);
            crypto_secretbox_easy(
                reinterpret_cast<unsigned char*>(cipher.data()),
                reinterpret_cast<const unsigned char*>(plain.constData()), plain.size(),
                reinterpret_cast<const unsigned char*>(nonce.constData()),
                reinterpret_cast<const unsigned char*>(derivedKey.constData())
            );
            sodium_memzero(derivedKey.data(), derivedKey.size());
            sodium_memzero(plain.data(), plain.size());

            QJsonObject obj;
            obj["salt"]   = QString::fromLatin1(salt.toBase64());
            obj["nonce"]  = QString::fromLatin1(nonce.toBase64());
            obj["cipher"] = QString::fromLatin1(cipher.toBase64());

            QDir().mkpath(QFileInfo(pathFor(accountId)).absolutePath());
            QFile f(pathFor(accountId));
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("Failed to write prekey store");
            f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            f.close();
         }

        // Removes a consumed OPK from local storage once an incoming handshake
        // has successfully used it. Caller re-persists via store() afterward.
        static void consumeOneTimePrekey(PrekeyBundle& bundle, qint64 keyId) {
            for (int i = 0; i < bundle.oneTimePrekeys.size(); ++i) {
                if (bundle.oneTimePrekeys[i].keyId == keyId) {
                    bundle.oneTimePrekeys.remove(i);
                    return;
                }
            }
        }

        static bool needsRotation(const SignedPrekey& current) {
            return QDateTime::currentMSecsSinceEpoch() - current.createdAtMs >= kSpkRotationMs;
        }


    private:
        static QString pathFor(const QString& accountId) {
            QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            return dir + "/dm_prekeys_" + accountId + ".json";
        }

        static QByteArray deriveKey(const QString& password, const QByteArray& salt) {
            QByteArray key(crypto_secretbox_KEYBYTES, 0);
            QByteArray pwBytes = password.toUtf8();
            if (crypto_pwhash(
                reinterpret_cast<unsigned char *>(key.data()), key.size(),
                pwBytes.constData(), pwBytes.size(),
                reinterpret_cast<const unsigned char *>(salt.constData()),
                crypto_pwhash_OPSLIMIT_INTERACTIVE,
                crypto_pwhash_MEMLIMIT_INTERACTIVE,
                crypto_pwhash_ALG_DEFAULT
                ) != 0) {
                    throw std::runtime_error("Argon2id key derivation failed (out of memory)");
            };
            return key;
        }

        static qint64 reserveKeyIdBlock(int count) {
            static qint64 cursor = 0;
            const qint64 base = qMax(cursor, QDateTime::currentMSecsSinceEpoch());
            cursor = base + count;
            return base;
        }

        static QJsonObject spkToJson(const SignedPrekey& spk) {
            QJsonObject o;
            o["keyId"]      = QString::number(spk.keyId);
            o["publicKey"]  = QString::fromLatin1(spk.publicKey.toBase64());
            o["privateKey"] = QString::fromLatin1(spk.privateKey.toBase64());
            o["signature"]  = QString::fromLatin1(spk.signature.toBase64());
            o["createdAtMs"]= QString::number(spk.createdAtMs);
            return o;
        }

        static SignedPrekey spkFromJson(const QJsonObject& o) {
            SignedPrekey spk;
            spk.keyId       = o["keyId"].toString().toLongLong();
            spk.publicKey   = QByteArray::fromBase64(o["publicKey"].toString().toLatin1());
            spk.privateKey  = QByteArray::fromBase64(o["privateKey"].toString().toLatin1());
            spk.signature   = QByteArray::fromBase64(o["signature"].toString().toLatin1());
            spk.createdAtMs = o["createdAtMs"].toString().toLongLong();
            return spk;
        }

        static QJsonObject opkToJson(const OneTimePrekey& opk) {
            QJsonObject o;
            o["keyId"]      = QString::number(opk.keyId);
            o["publicKey"]  = QString::fromLatin1(opk.publicKey.toBase64());
            o["privateKey"] = QString::fromLatin1(opk.privateKey.toBase64());
            return o;
        }

        static OneTimePrekey opkFromJson(const QJsonObject& o) {
            OneTimePrekey opk;
            opk.keyId      = o["keyId"].toString().toLongLong();
            opk.publicKey  = QByteArray::fromBase64(o["publicKey"].toString().toLatin1());
            opk.privateKey = QByteArray::fromBase64(o["privateKey"].toString().toLatin1());
            return opk;
        }
    };
}
