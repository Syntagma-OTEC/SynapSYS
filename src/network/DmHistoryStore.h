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
        };

        // Default true if no file exists yet — matches "keep history" as the
        // sane default for a brand-new conversation, same as most chat apps.
        static bool historyEnabled(const QString& ownAccountId, const QString& peerUserId) {
            QFile f(pathFor(ownAccountId, peerUserId));
            if (!f.exists() || !f.open(QIODevice::ReadOnly)) return true;
            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            f.close();
            return obj["historyEnabled"].toBool(true);
        }

        // Flips the mode only. Never touches whatever's already stored — turning
        // history off just stops future appendMessage() calls from writing
        // anything; turning it back on doesn't backfill the ephemeral gap,
        // since nothing was saved during that window in the first place.
        static void setHistoryEnabled(const QString& ownAccountId, const QString& peerUserId,
                                       const QString& password, bool enabled) {
            QVector<MessageRecord> existing;
            try {
                existing = load(ownAccountId, peerUserId, password);
            } catch (const std::exception&) {
                // No readable file yet — fine, we're about to create one.
            }
            save(ownAccountId, peerUserId, password, existing, enabled);
        }

        static QVector<MessageRecord> load(const QString& ownAccountId, const QString& peerUserId, const QString& password) {
            QVector<MessageRecord> result;
            QFile f(pathFor(ownAccountId, peerUserId));
            if (!f.exists() || !f.open(QIODevice::ReadOnly)) return result;

            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            f.close();

            // No messages ever stored (e.g. conversation has always been ephemeral) —
            // salt/nonce/cipher fields simply won't be present.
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
                    m["from"].toString(), m["to"].toString(),
                    m["text"].toString(), m["ts"].toString().toLongLong()
                });
            }
            return result;
        }

        // No-op if history is currently disabled for this peer.
        static void appendMessage(const QString& ownAccountId, const QString& peerUserId,
                                   const QString& password, const MessageRecord& msg) {
            if (!historyEnabled(ownAccountId, peerUserId)) return;

            QVector<MessageRecord> existing = load(ownAccountId, peerUserId, password);
            existing.push_back(msg);
            save(ownAccountId, peerUserId, password, existing, true);
        }

        // Re-encrypts everything currently stored for this peer under a fresh,
        // separate passphrase into a single portable file. Works regardless of
        // whether the conversation is currently in keep or ephemeral mode —
        // it's exporting whatever's actually on disk right now, which could be
        // a full history, a partial one (mode was switched mid-conversation),
        // or nothing at all if nothing was ever saved.
        static void exportHistory(const QString& ownAccountId, const QString& peerUserId,
                                   const QString& password, const QString& exportPath,
                                   const QString& exportPassphrase) {
            QVector<MessageRecord> messages = load(ownAccountId, peerUserId, password);

            QJsonArray arr;
            for (const auto& m : messages) {
                QJsonObject o;
                o["from"] = m.fromUserId;
                o["to"]   = m.toUserId;
                o["text"] = m.plaintext;
                o["ts"]   = QString::number(m.timestampMs);
                arr.push_back(o);
            }
            QByteArray plain = QJsonDocument(arr).toJson(QJsonDocument::Compact);

            QByteArray salt(crypto_pwhash_SALTBYTES, 0);
            randombytes_buf(salt.data(), salt.size());
            QByteArray derivedKey = deriveKey(exportPassphrase, salt);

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
            obj["format"] = "synapsys-dm-export-v1";   // lets importHistory sanity-check the file
            obj["salt"]   = QString::fromLatin1(salt.toBase64());
            obj["nonce"]  = QString::fromLatin1(nonce.toBase64());
            obj["cipher"] = QString::fromLatin1(cipher.toBase64());

            QDir().mkpath(QFileInfo(exportPath).absolutePath());
            QFile f(exportPath);
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("Failed to write export file");
            f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            f.close();
        }

        // Reads a portable export file. Purely a read/decrypt — caller decides
        // what to do with the returned messages (display-only viewer, or merge
        // into a local conversation, etc).
        static QVector<MessageRecord> importHistory(const QString& importPath, const QString& exportPassphrase) {
            QVector<MessageRecord> result;
            QFile f(importPath);
            if (!f.exists() || !f.open(QIODevice::ReadOnly))
                throw std::runtime_error("Export file not found");

            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            f.close();

            if (obj["format"].toString() != "synapsys-dm-export-v1")
                throw std::runtime_error("Not a recognized SynapSYS DM export file");

            QByteArray salt   = QByteArray::fromBase64(obj["salt"].toString().toLatin1());
            QByteArray nonce  = QByteArray::fromBase64(obj["nonce"].toString().toLatin1());
            QByteArray cipher = QByteArray::fromBase64(obj["cipher"].toString().toLatin1());
            if (salt.size() != crypto_pwhash_SALTBYTES)
                throw std::runtime_error("Corrupted export file (bad salt)");

            QByteArray derivedKey = deriveKey(exportPassphrase, salt);
            QByteArray plain(cipher.size() - crypto_secretbox_MACBYTES, 0);
            if (plain.size() <= 0 || crypto_secretbox_open_easy(
                    reinterpret_cast<unsigned char*>(plain.data()),
                    reinterpret_cast<const unsigned char*>(cipher.constData()), cipher.size(),
                    reinterpret_cast<const unsigned char*>(nonce.constData()),
                    reinterpret_cast<const unsigned char*>(derivedKey.constData())
                ) != 0) {
                sodium_memzero(derivedKey.data(), derivedKey.size());
                throw std::runtime_error("Failed to decrypt export — wrong passphrase or corrupted file");
            }
            sodium_memzero(derivedKey.data(), derivedKey.size());

            QJsonArray arr = QJsonDocument::fromJson(plain).array();
            sodium_memzero(plain.data(), plain.size());

            for (const QJsonValue& v : arr) {
                QJsonObject m = v.toObject();
                result.push_back({
                    m["from"].toString(), m["to"].toString(),
                    m["text"].toString(), m["ts"].toString().toLongLong()
                });
            }
            return result;
        }

    private:
        static void save(const QString& ownAccountId, const QString& peerUserId, const QString& password,
                          const QVector<MessageRecord>& messages, bool enabled) {
            QJsonObject obj;
            obj["historyEnabled"] = enabled;

            // Only bother writing an encrypted blob if there's actually something
            // to store — an ephemeral conversation that's never had history on
            // stays as just the flag, no salt/nonce/cipher fields at all.
            if (!messages.isEmpty()) {
                QJsonArray arr;
                for (const auto& m : messages) {
                    QJsonObject o;
                    o["from"] = m.fromUserId;
                    o["to"]   = m.toUserId;
                    o["text"] = m.plaintext;
                    o["ts"]   = QString::number(m.timestampMs);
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

                obj["salt"]   = QString::fromLatin1(salt.toBase64());
                obj["nonce"]  = QString::fromLatin1(nonce.toBase64());
                obj["cipher"] = QString::fromLatin1(cipher.toBase64());
            }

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