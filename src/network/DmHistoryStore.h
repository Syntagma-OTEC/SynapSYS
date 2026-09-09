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
#include <QDir>
#include <stdexcept>

namespace synapsys::network {

    class DmHistoryStore {
    public:
        struct MessageRecord {
            QString fromUserId;
            QString toUserId;
            QString plaintext;
            qint64  timestampMs = 0;
            bool edited = false;
        };

        static QVector<MessageRecord> load(const QString& ownAccountId, const QString& peerUserId, const QString& password) {
            QVector<MessageRecord> result;
            QFile f(pathFor(ownAccountId, peerUserId));
            if (!f.exists() || !f.open(QIODevice::ReadOnly)) return result;

            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            f.close();
            if (!obj.contains("cipher")) return result;

            QByteArray salt   = QByteArray::fromBase64(obj["salt"].toString().toLatin1());
            QByteArray nonce  = QByteArray::fromBase64(obj["nonce"].toString().toLatin1());
            QByteArray cipher = QByteArray::fromBase64(obj["cipher"].toString().toLatin1());
            if (salt.size() != crypto_pwhash_SALTBYTES) return result;

            QByteArray derivedKey = deriveKey(password, salt);
            QByteArray plain(cipher.size() - crypto_secretbox_MACBYTES, 0);
            if (plain.size() <= 0 || crypto_secretbox_open_easy(
                    reinterpret_cast<unsigned char*>(plain.data()),
                    reinterpret_cast<const unsigned char*>(cipher.constData()), cipher.size(),
                    reinterpret_cast<const unsigned char*>(nonce.constData()),
                    reinterpret_cast<const unsigned char*>(derivedKey.constData())
                ) != 0) {
                sodium_memzero(derivedKey.data(), derivedKey.size());
                throw std::runtime_error("Failed to decrypt DM history — wrong password or corrupted file");
            }
            sodium_memzero(derivedKey.data(), derivedKey.size());

            QJsonArray arr = QJsonDocument::fromJson(plain).array();
            sodium_memzero(plain.data(), plain.size());

            for (const QJsonValue& v : arr) {
                QJsonObject m = v.toObject();
                result.push_back({
                    m["from"].toString(),
                    m["to"].toString(),
                    m["text"].toString(),
                    m["ts"].toString().toLongLong(),
                    m["edited"].toBool(false)
                });
            }
            return result;
        }

        // Caller decides whether to call this at all — for ephemeral sessions,
        // AppController simply never calls appendMessage in the first place.
        static void appendMessage(const QString& ownAccountId, const QString& peerUserId,
                                   const QString& password, const MessageRecord& msg) {
            QVector<MessageRecord> existing = load(ownAccountId, peerUserId, password);
            existing.push_back(msg);
            save(ownAccountId, peerUserId, password, existing);
        }

        static void remove(const QString& ownAccountId, const QString& peerUserId) {
            QFile::remove(pathFor(ownAccountId, peerUserId));
        }


        static bool editMessage(const QString& ownAccountId, const QString& peerUserId,
                                 const QString& password, qint64 timestampMs, const QString& newPlaintext) {
            QVector<MessageRecord> existing = load(ownAccountId, peerUserId, password);
            bool found = false;
            for (auto& m : existing) {
                if (m.timestampMs == timestampMs) { m.plaintext = newPlaintext; m.edited = true; found = true; break; }
            }
            if (!found) return false;
            save(ownAccountId, peerUserId, password, existing);
            return true;
        }

        static bool deleteMessageRecord(const QString& ownAccountId, const QString& peerUserId,
                                         const QString& password, qint64 timestampMs) {
            QVector<MessageRecord> existing = load(ownAccountId, peerUserId, password);
            int before = existing.size();
            existing.erase(std::remove_if(existing.begin(), existing.end(),
                [&](const MessageRecord& m) { return m.timestampMs == timestampMs; }), existing.end());
            if (existing.size() == before) return false;
            save(ownAccountId, peerUserId, password, existing);
            return true;
        }

    private:
        static void save(const QString& ownAccountId, const QString& peerUserId,
                          const QString& password, const QVector<MessageRecord>& messages) {
            QJsonArray arr;
            for (const auto& m : messages) {
                QJsonObject o;
                o["from"] = m.fromUserId;
                o["to"]   = m.toUserId;
                o["text"] = m.plaintext;
                o["ts"]   = QString::number(m.timestampMs);
                o["edited"] = m.edited;
                arr.push_back(o);
            }
            QByteArray plain = QJsonDocument(arr).toJson(QJsonDocument::Compact);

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

            QString path = pathFor(ownAccountId, peerUserId);
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("Failed to write DM history store");
            f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            f.close();
        }

        static QString pathFor(const QString& ownAccountId, const QString& peerUserId) {
            QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            return dir + "/dm_history_" + ownAccountId + "_" + peerUserId + ".json";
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