/**
 * @file DmIdentityService.h
 * @brief Generates and manages each account's long-term X25519 DM identity
 *        keypair. The private key is encrypted at rest with a key derived
 *        from the account's login password via Argon2id, and never leaves
 *        the client. Only the public key is ever uploaded to the server.
 * @author SashexSRB
 */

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
            QByteArray publicKey;
            QByteArray privateKey;
        };

        static Identity load(const QString& accountId, const QString& password) {
            QFile f(pathFor(accountId));
            if (!f.exists() || !f.open(QIODevice::ReadOnly))
                throw std::runtime_error("No DM identity found for this account");

            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            f.close();

            QByteArray salt      = QByteArray::fromBase64(obj["salt"].toString().toLatin1());
            QByteArray nonce     = QByteArray::fromBase64(obj["nonce"].toString().toLatin1());
            QByteArray cipher    = QByteArray::fromBase64(obj["cipher"].toString().toLatin1());
            QByteArray publicKey = QByteArray::fromBase64(obj["publicKey"].toString().toLatin1());

            if (salt.size() != crypto_pwhash_SALTBYTES)
                throw std::runtime_error("Corrupted DM identity file (bad salt)");

            QByteArray derivedKey = deriveKey(password, salt);

            QByteArray privateKey(crypto_box_SECRETKEYBYTES, 0);
            if (cipher.size() != crypto_box_SECRETKEYBYTES + crypto_secretbox_MACBYTES)
                throw std::runtime_error("Corrupted DM identity file (bad ciphertext size)");

            if (crypto_secretbox_open_easy(
                    reinterpret_cast<unsigned char*>(privateKey.data()),
                    reinterpret_cast<const unsigned char*>(cipher.constData()), cipher.size(),
                    reinterpret_cast<const unsigned char*>(nonce.constData()),
                    reinterpret_cast<const unsigned char*>(derivedKey.constData())
                ) != 0) {
                sodium_memzero(derivedKey.data(), derivedKey.size());
                throw std::runtime_error("Failed to decrypt DM identity — wrong password or corrupted file");
            }

            sodium_memzero(derivedKey.data(), derivedKey.size());
            return Identity{publicKey, privateKey};
        }

        static bool exists(const QString& accountId) {
            return QFile::exists(pathFor(accountId));
        }

        static Identity generateAndStore(const QString& accountId, const QString& password) {
            QByteArray publicKey(crypto_box_PUBLICKEYBYTES, 0);
            QByteArray privateKey(crypto_box_SECRETKEYBYTES, 0);
            crypto_box_keypair(
                reinterpret_cast<unsigned char*>(publicKey.data()),
                reinterpret_cast<unsigned char*>(privateKey.data())
            );

            QByteArray salt(crypto_pwhash_SALTBYTES, 0);
            randombytes_buf(salt.data(), salt.size());

            QByteArray derivedKey = deriveKey(password, salt);

            QByteArray nonce(crypto_secretbox_NONCEBYTES, 0);
            randombytes_buf(nonce.data(), nonce.size());

            QByteArray cipher(crypto_box_SECRETKEYBYTES + crypto_secretbox_MACBYTES, 0);
            crypto_secretbox_easy(
                reinterpret_cast<unsigned char*>(cipher.data()),
                reinterpret_cast<const unsigned char*>(privateKey.constData()), privateKey.size(),
                reinterpret_cast<const unsigned char*>(nonce.constData()),
                reinterpret_cast<const unsigned char*>(derivedKey.constData())
            );
            sodium_memzero(derivedKey.data(), derivedKey.size());

            QJsonObject obj;
            obj["salt"]      = QString::fromLatin1(salt.toBase64());
            obj["nonce"]     = QString::fromLatin1(nonce.toBase64());
            obj["cipher"]    = QString::fromLatin1(cipher.toBase64());
            obj["publicKey"] = QString::fromLatin1(publicKey.toBase64());

            QDir().mkpath(QFileInfo(pathFor(accountId)).absolutePath());
            QFile f(pathFor(accountId));
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("Failed to write DM identity file");
            f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            f.close();

            return Identity{publicKey, privateKey};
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