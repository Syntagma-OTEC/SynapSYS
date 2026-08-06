#pragma once

#include <sodium.h>
#include <QByteArray>
#include <QString>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QDir>
#include <stdexcept>

namespace synapsys::network {

    class DmIdentityService {
    public:
        struct Identity {
            QByteArray dhPublicKey;
            QByteArray dhPrivateKey;
            QByteArray signPublicKey;
            QByteArray signPrivateKey;
        };

        static Identity load(const QString& accountId, const QString& password) {
            QFile f(pathFor(accountId));
            if (!f.exists() || !f.open(QIODevice::ReadOnly))
                throw std::runtime_error("No DM identity found for this account");

            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            f.close();

            QByteArray salt   = QByteArray::fromBase64(obj["salt"].toString().toLatin1());
            QByteArray nonce  = QByteArray::fromBase64(obj["nonce"].toString().toLatin1());
            QByteArray cipher = QByteArray::fromBase64(obj["cipher"].toString().toLatin1());

            QByteArray dhPublicKey   = QByteArray::fromBase64(obj["dhPublicKey"].toString().toLatin1());
            QByteArray signPublicKey = QByteArray::fromBase64(obj["signPublicKey"].toString().toLatin1());

            if (salt.size() != crypto_pwhash_SALTBYTES)
                throw std::runtime_error("Corrupted DM identity file (bad salt)");

            QByteArray derivedKey = deriveKey(password, salt);

            // Plaintext layout inside the sealed blob: dhPrivateKey || signPrivateKey
            const int plainLen = crypto_box_SECRETKEYBYTES + crypto_sign_SECRETKEYBYTES;
            QByteArray plain(plainLen, 0);

            if (cipher.size() != plainLen + crypto_secretbox_MACBYTES)
                throw std::runtime_error("Corrupted DM identity file (bad ciphertext size)");

            if (crypto_secretbox_open_easy(
                    reinterpret_cast<unsigned char*>(plain.data()),
                    reinterpret_cast<const unsigned char*>(cipher.constData()), cipher.size(),
                    reinterpret_cast<const unsigned char*>(nonce.constData()),
                    reinterpret_cast<const unsigned char*>(derivedKey.constData())
                ) != 0) {
                sodium_memzero(derivedKey.data(), derivedKey.size());
                throw std::runtime_error("Failed to decrypt DM identity — wrong password or corrupted file");
            }
            sodium_memzero(derivedKey.data(), derivedKey.size());

            QByteArray dhPrivateKey   = plain.left(crypto_box_SECRETKEYBYTES);
            QByteArray signPrivateKey = plain.mid(crypto_box_SECRETKEYBYTES);
            sodium_memzero(plain.data(), plain.size());

            return Identity{dhPublicKey, dhPrivateKey, signPublicKey, signPrivateKey};
        }

        static bool exists(const QString& accountId) {
            return QFile::exists(pathFor(accountId));
        }

        static Identity generateAndStore(const QString& accountId, const QString& password) {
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

            QByteArray salt(crypto_pwhash_SALTBYTES, 0);
            randombytes_buf(salt.data(), salt.size());
            QByteArray derivedKey = deriveKey(password, salt);

            QByteArray nonce(crypto_secretbox_NONCEBYTES, 0);
            randombytes_buf(nonce.data(), nonce.size());

            QByteArray plain = dhPrivateKey + signPrivateKey;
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
            obj["salt"]          = QString::fromLatin1(salt.toBase64());
            obj["nonce"]         = QString::fromLatin1(nonce.toBase64());
            obj["cipher"]        = QString::fromLatin1(cipher.toBase64());
            obj["dhPublicKey"]   = QString::fromLatin1(dhPublicKey.toBase64());
            obj["signPublicKey"] = QString::fromLatin1(signPublicKey.toBase64());

            QDir().mkpath(QFileInfo(pathFor(accountId)).absolutePath());
            QFile f(pathFor(accountId));
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("Failed to write DM identity file");
            f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            f.close();

            return Identity{dhPublicKey, dhPrivateKey, signPublicKey, signPrivateKey};
        }

    private:
        static QString pathFor(const QString& accountId) {
            QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            return dir + "/dm_identity_" + accountId + ".json";
        }

        static QByteArray deriveKey(const QString& password, const QByteArray& salt) {
            QByteArray key(crypto_secretbox_KEYBYTES, 0);
            QByteArray pwBytes = password.toUtf8();

            if (crypto_pwhash(
                    reinterpret_cast<unsigned char*>(key.data()), key.size(),
                    pwBytes.constData(), pwBytes.size(),
                    reinterpret_cast<const unsigned char*>(salt.constData()),
                    crypto_pwhash_OPSLIMIT_INTERACTIVE,
                    crypto_pwhash_MEMLIMIT_INTERACTIVE,
                    crypto_pwhash_ALG_DEFAULT
                ) != 0) {
                throw std::runtime_error("Argon2id key derivation failed (out of memory?)");
            }
            return key;
        }
    };

}