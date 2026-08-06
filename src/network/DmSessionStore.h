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

    class DmSessionStore {
    public:
        static bool exists(const QString& ownAccountId, const QString& peerAccountId) {
            return QFile::exists(pathFor(ownAccountId, peerAccountId));
        }

        static QByteArray load(const QString& ownAccountId, const QString& peerAccountId, const QString& password) {
            QFile f(pathFor(ownAccountId, peerAccountId));
            if (!f.exists() || !f.open(QIODevice::ReadOnly))
                throw std::runtime_error("No DM session found for this peer");

            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            f.close();

            QByteArray salt   = QByteArray::fromBase64(obj["salt"].toString().toLatin1());
            QByteArray nonce  = QByteArray::fromBase64(obj["nonce"].toString().toLatin1());
            QByteArray cipher = QByteArray::fromBase64(obj["cipher"].toString().toLatin1());

            QByteArray derivedKey = deriveKey(password, salt);
            QByteArray plain(cipher.size() - crypto_secretbox_MACBYTES, 0);

            if (crypto_secretbox_open_easy(
                    reinterpret_cast<unsigned char*>(plain.data()),
                    reinterpret_cast<const unsigned char*>(cipher.constData()), cipher.size(),
                    reinterpret_cast<const unsigned char*>(nonce.constData()),
                    reinterpret_cast<const unsigned char*>(derivedKey.constData())
                ) != 0) {
                sodium_memzero(derivedKey.data(), derivedKey.size());
                throw std::runtime_error("Failed to decrypt DM session — wrong password or corrupted file");
            }
            sodium_memzero(derivedKey.data(), derivedKey.size());
            return plain;   // the raw 32-byte session key
        }

        static void store(const QString& ownAccountId, const QString& peerAccountId,
                           const QString& password, const QByteArray& sessionKey) {
            QByteArray salt(crypto_pwhash_SALTBYTES, 0);
            randombytes_buf(salt.data(), salt.size());
            QByteArray derivedKey = deriveKey(password, salt);

            QByteArray nonce(crypto_secretbox_NONCEBYTES, 0);
            randombytes_buf(nonce.data(), nonce.size());

            QByteArray cipher(sessionKey.size() + crypto_secretbox_MACBYTES, 0);
            crypto_secretbox_easy(
                reinterpret_cast<unsigned char*>(cipher.data()),
                reinterpret_cast<const unsigned char*>(sessionKey.constData()), sessionKey.size(),
                reinterpret_cast<const unsigned char*>(nonce.constData()),
                reinterpret_cast<const unsigned char*>(derivedKey.constData())
            );
            sodium_memzero(derivedKey.data(), derivedKey.size());

            QJsonObject obj;
            obj["salt"]   = QString::fromLatin1(salt.toBase64());
            obj["nonce"]  = QString::fromLatin1(nonce.toBase64());
            obj["cipher"] = QString::fromLatin1(cipher.toBase64());

            QString path = pathFor(ownAccountId, peerAccountId);
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("Failed to write DM session store");
            f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            f.close();
        }

    private:
        static QString pathFor(const QString& ownAccountId, const QString& peerAccountId) {
            QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            return dir + "/dm_session_" + ownAccountId + "_" + peerAccountId + ".json";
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