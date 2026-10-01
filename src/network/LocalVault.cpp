#include "LocalVault.h"
#include "src/utils/AppPaths.h"
#include "src/utils/LoginCredential.h"

#include <sodium.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QRegularExpression>
#include <QDateTime>
#include <QDebug>
#include <stdexcept>

using synapsys::utils::appDataDir;

namespace synapsys::network {

namespace {
    constexpr int   kVaultVersion = 1;
    constexpr auto  kWrapPassword = "password";
    constexpr auto  kWrapBackup   = "backup";

    // Versioned, so a future change to the derivation is distinguishable rather
    // than silently producing wraps that no longer open.
    constexpr auto  kBackupDomain = "synapsys-dm-vault-backup-v1";

    QByteArray b64(const QJsonObject& obj, const char* key) {
        return QByteArray::fromBase64(obj[QLatin1String(key)].toString().toLatin1());
    }

    QString toB64(const QByteArray& raw) {
        return QString::fromLatin1(raw.toBase64());
    }

    /** @brief The secrets a pre-vault file may be sealed under: the current one, then the legacy one if any. */
    QStringList legacySecretsTo(const QString& storageSecret, const QString& legacySecret) {
        QStringList secrets{ storageSecret };
        if (!legacySecret.isEmpty() && legacySecret != storageSecret) secrets << legacySecret;
        return secrets;
    }
}

// --- Unlocking ---

LocalVault::Unlocked LocalVault::unlock(const QString& accountId, const QString& storageSecret,
                                        const QString& legacySecret) {
    if (!isAccountId(accountId)) throw std::invalid_argument("LocalVault: account id is not shaped like one");
    Unlocked result;
    const QString path = vaultPathFor(accountId);

    if (QFile::exists(path)) {
        QJsonObject vault = readJson(path);

        result.masterKey = openWrapOfType(vault, kWrapPassword, storageSecret);

        // Vaults from before the storage secret had its own domain are wrapped
        // under the old one. Opened once with it, then re-wrapped under the new
        // secret, so the old value stops being useful from here on.
        if (result.masterKey.size() != crypto_secretbox_KEYBYTES && !legacySecret.isEmpty()) {
            result.masterKey = openWrapOfType(vault, kWrapPassword, legacySecret);
            if (result.masterKey.size() == crypto_secretbox_KEYBYTES) {
                replacePasswordWrap(vault, result.masterKey, storageSecret);
                writeJsonAtomically(path, vault);
                qInfo() << "LocalVault: re-wrapped the vault for account" << accountId
                        << "under the domain-separated storage secret.";
            }
        }

        if (result.masterKey.size() == crypto_secretbox_KEYBYTES) {
            // Idempotent, so running it on every unlock lets an interrupted first run
            // finish itself. Both secrets on each file in one pass.
            result.discarded = migrateLegacyFiles(accountId, legacySecretsTo(storageSecret, legacySecret),
                                                  result.masterKey);
            return result;
        }

        // The password changed somewhere this device did not see, or the
        // server named an account whose vault this password never opened.
        // Either way nothing on disk is readable with what is at hand. Start
        // over rather than failing every login, but keep what was there: a
        // password remembered later, or a server that lied once, must not
        // have cost the history for good.
        qWarning() << "LocalVault: vault for account" << accountId
                   << "cannot be opened with the current password; setting local DM material aside.";

        // Counted before the move and excluding the vault, since this number is
        // shown to the user as conversations lost.
        result.discarded = static_cast<int>(storeFilesFor(accountId).size());
        setAside(accountId);
        result.reset = true;
    }

    // Fresh vault - either first use on this device, or the reset above.
    result.masterKey = QByteArray(crypto_secretbox_KEYBYTES, 0);
    randombytes_buf(result.masterKey.data(), static_cast<size_t>(result.masterKey.size()));

    QJsonArray wraps;
    wraps.push_back(makeWrap(result.masterKey, storageSecret, kWrapPassword));

    QJsonObject vault;
    vault["version"] = kVaultVersion;
    vault["wraps"]   = wraps;

    QDir().mkpath(QFileInfo(path).absolutePath());
    writeJsonAtomically(path, vault);

    if (!result.reset)
        result.discarded = migrateLegacyFiles(accountId, legacySecretsTo(storageSecret, legacySecret),
                                              result.masterKey);
    return result;
}

void LocalVault::rekey(const QString& accountId, const QString& oldSecret, const QString& newSecret,
                       const QString& legacyOldSecret) {
    const QString path = vaultPathFor(accountId);
    if (!QFile::exists(path))
        throw std::runtime_error("No vault to re-key for this account");

    QJsonObject vault = readJson(path);

    QByteArray masterKey = openWrapOfType(vault, kWrapPassword, oldSecret);
    if (masterKey.size() != crypto_secretbox_KEYBYTES && !legacyOldSecret.isEmpty())
        masterKey = openWrapOfType(vault, kWrapPassword, legacyOldSecret);
    if (masterKey.size() != crypto_secretbox_KEYBYTES)
        throw std::runtime_error("Current password does not open the local vault");

    replacePasswordWrap(vault, masterKey, newSecret);
    sodium_memzero(masterKey.data(), static_cast<size_t>(masterKey.size()));
    writeJsonAtomically(path, vault);
}

// --- Backup-code wraps ---

QString LocalVault::backupCodeSecret(const QString& code) {
    // A code of the current kind in the one form it is checked in, however
    // it was typed. One of the older kind, which the server made, as the
    // recovery form always sent it: its wraps were made that way.
    const QString current = synapsys::auth::normalizedBackupCode(code);
    const QByteArray normalized = (current.isEmpty() ? code.trimmed().toUpper() : current).toUtf8();

    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(QByteArrayLiteral(kBackupDomain));
    h.addData(normalized);
    return QString::fromLatin1(h.result().toHex());
}

void LocalVault::setBackupCodeWraps(const QString& accountId,
                                    const QByteArray& masterKey,
                                    const QStringList& codes)
{
    const QString path = vaultPathFor(accountId);
    if (!QFile::exists(path))
        throw std::runtime_error("No vault to add backup-code wraps to");

    QJsonObject vault = readJson(path);

    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() != QLatin1String(kWrapBackup))
            kept.push_back(v);
    }
    for (const QString& code : codes) {
        if (code.trimmed().isEmpty()) continue;
        kept.push_back(makeWrap(masterKey, backupCodeSecret(code), kWrapBackup));
    }

    vault["version"] = kVaultVersion;
    vault["wraps"]   = kept;
    writeJsonAtomically(path, vault);
}

int LocalVault::backupCodeWrapCount(const QString& accountId) {
    const QJsonObject vault = readJson(vaultPathFor(accountId));
    int n = 0;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() == QLatin1String(kWrapBackup)) ++n;
    }
    return n;
}

void LocalVault::recoverWithBackupCode(const QString& accountId,
                                       const QString& code,
                                       const QString& newStorageSecret)
{
    const QString path = vaultPathFor(accountId);
    if (!QFile::exists(path))
        throw std::runtime_error("No vault on this device for that account");

    QJsonObject vault = readJson(path);

    int usedIndex = -1;
    QByteArray masterKey = openWrapOfType(vault, kWrapBackup, backupCodeSecret(code), &usedIndex);
    if (masterKey.size() != crypto_secretbox_KEYBYTES)
        throw std::runtime_error("No backup-code wrap on this device matches that code");

    // The server has just consumed this code, so its wrap must go with it -
    // otherwise a spent code would keep opening the vault forever.
    QJsonArray wraps = vault["wraps"].toArray();
    wraps.removeAt(usedIndex);
    vault["wraps"] = wraps;

    replacePasswordWrap(vault, masterKey, newStorageSecret);
    sodium_memzero(masterKey.data(), static_cast<size_t>(masterKey.size()));
    writeJsonAtomically(path, vault);
}

int LocalVault::purge(const QString& accountId) {
    // The id comes from the server. One that is not shaped like an id
    // names nothing here, and nothing is removed for it.
    if (!isAccountId(accountId)) return 0;
    int removed = 0;
    for (const QString& f : storeFilesFor(accountId)) {
        if (QFile::remove(f)) ++removed;
    }
    if (QFile::remove(vaultPathFor(accountId))) ++removed;
    // Kept apart in folders of their own, and as unreadable without the
    // master key as the rest: DM images, whose keys were in the history,
    // and GIF favourites, sealed under the key itself.
    for (const QString& sub : { QStringLiteral("attachments/dm"), QStringLiteral("gifs") }) {
        QDir dir(accountFolder(sub, accountId));
        if (insideDataDir(dir) && dir.exists() && dir.removeRecursively()) ++removed;
    }
    return removed;
}

bool LocalVault::insideDataDir(const QDir& dir) {
    // Resolved, links and all, before anything recursive is done there.
    const QString root = QDir(dataDir()).canonicalPath();
    const QString path = dir.canonicalPath();
    return !root.isEmpty() && !path.isEmpty() && path.startsWith(root + QLatin1Char('/'));
}

int LocalVault::setAside(const QString& accountId) {
    // Renamed, not removed: everything the account had, under a suffix that
    // says when it was set aside, where somebody with the right password can
    // still find it.
    const QString suffix = QStringLiteral(".unreadable-")
                         + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddhhmmss"));
    if (!isAccountId(accountId)) return 0;
    int moved = 0;
    QStringList files = storeFilesFor(accountId);
    files << vaultPathFor(accountId);
    for (const QString& f : files) {
        if (!QFile::exists(f)) continue;
        if (QFile::rename(f, f + suffix)) ++moved;
        else qWarning() << "LocalVault: could not set aside" << f;
    }
    for (const QString& sub : { QStringLiteral("attachments/dm"), QStringLiteral("gifs") }) {
        const QString dir = accountFolder(sub, accountId);
        if (!insideDataDir(QDir(dir)) || !QDir(dir).exists()) continue;
        if (QDir().rename(dir, dir + suffix)) ++moved;
        else qWarning() << "LocalVault: could not set aside" << dir;
    }
    return moved;
}

bool LocalVault::exists(const QString& accountId) {
    return QFile::exists(vaultPathFor(accountId));
}

QString LocalVault::serverTag(const QByteArray& serverIdentityKey) {
    if (serverIdentityKey.size() != crypto_sign_PUBLICKEYBYTES) return {};
    static const QByteArray tag("synapsys-vault-server-v1", 25);   // with its terminating zero
    unsigned char out[16];
    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, sizeof(out));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(tag.constData()), static_cast<unsigned long long>(tag.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(serverIdentityKey.constData()),
                              static_cast<unsigned long long>(serverIdentityKey.size()));
    crypto_generichash_final(&state, out, sizeof(out));
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
}

QString LocalVault::boundServer(const QString& accountId) {
    if (!isAccountId(accountId) || !exists(accountId)) return {};
    static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    const QString tag = readJson(vaultPathFor(accountId)).value("server").toString();
    return shape.match(tag).hasMatch() ? tag : QString();
}

void LocalVault::bindToServer(const QString& accountId, const QString& tag) {
    if (!isAccountId(accountId) || !exists(accountId) || tag.isEmpty())
        throw std::runtime_error("LocalVault: no vault to bind");
    QJsonObject vault = readJson(vaultPathFor(accountId));
    vault["server"] = tag;
    writeJsonAtomically(vaultPathFor(accountId), vault);
}

// --- The shared envelope ---

QJsonObject LocalVault::seal(const QByteArray& key, const QByteArray& plaintext) {
    if (key.size() != crypto_secretbox_KEYBYTES)
        throw std::runtime_error("Seal attempted with a key of the wrong size");

    QByteArray nonce(crypto_secretbox_NONCEBYTES, 0);
    randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));

    QByteArray cipher(plaintext.size() + crypto_secretbox_MACBYTES, 0);
    crypto_secretbox_easy(
        reinterpret_cast<unsigned char*>(cipher.data()),
        reinterpret_cast<const unsigned char*>(plaintext.constData()),
        static_cast<unsigned long long>(plaintext.size()),
        reinterpret_cast<const unsigned char*>(nonce.constData()),
        reinterpret_cast<const unsigned char*>(key.constData())
    );

    QJsonObject envelope;
    envelope["nonce"]  = toB64(nonce);
    envelope["cipher"] = toB64(cipher);
    return envelope;
}

QByteArray LocalVault::open(const QByteArray& key, const QJsonObject& envelope) {
    if (key.size() != crypto_secretbox_KEYBYTES)
        throw std::runtime_error("Open attempted with a key of the wrong size");

    const QByteArray nonce  = b64(envelope, "nonce");
    const QByteArray cipher = b64(envelope, "cipher");

    if (nonce.size() != crypto_secretbox_NONCEBYTES)
        throw std::runtime_error("Corrupted sealed file (bad nonce)");
    if (cipher.size() < crypto_secretbox_MACBYTES)
        throw std::runtime_error("Corrupted sealed file (bad ciphertext size)");

    QByteArray plain(cipher.size() - crypto_secretbox_MACBYTES, 0);
    if (crypto_secretbox_open_easy(
            reinterpret_cast<unsigned char*>(plain.data()),
            reinterpret_cast<const unsigned char*>(cipher.constData()),
            static_cast<unsigned long long>(cipher.size()),
            reinterpret_cast<const unsigned char*>(nonce.constData()),
            reinterpret_cast<const unsigned char*>(key.constData())
        ) != 0) {
        throw std::runtime_error("Failed to open sealed file - wrong key or corrupted file");
    }
    return plain;
}

// --- Files ---

QString LocalVault::dataDir() {
    return appDataDir();
}

bool LocalVault::isAccountId(const QString& accountId) {
    // The server hands this out and it becomes part of file names here, and
    // of name filters and folders that get deleted: exactly what the server
    // makes, 32 hex digits, so nothing that means anything to a path or a
    // wildcard ever reaches the disk.
    static const QRegularExpression shape(QStringLiteral("\\A[0-9A-Fa-f]{32}\\z"));
    return shape.match(accountId).hasMatch();
}

bool LocalVault::isPeerId(const QString& userId) {
    // A user id: decimal digits, as the server sends them.
    static const QRegularExpression shape(QStringLiteral("\\A[0-9]{1,20}\\z"));
    return shape.match(userId).hasMatch();
}

QString LocalVault::accountFile(const QString& prefix, const QString& accountId, const QString& peerUserId) {
    if (!isAccountId(accountId)) return QString();
    if (peerUserId.isNull()) return dataDir() + QLatin1Char('/') + prefix + accountId + QStringLiteral(".json");
    if (!isPeerId(peerUserId)) return QString();
    return dataDir() + QLatin1Char('/') + prefix + accountId + QLatin1Char('_') + peerUserId + QStringLiteral(".json");
}

QString LocalVault::accountFolder(const QString& sub, const QString& accountId) {
    if (!isAccountId(accountId)) return QString();
    return dataDir() + QLatin1Char('/') + sub + QLatin1Char('/') + accountId;
}

QString LocalVault::vaultPathFor(const QString& accountId) {
    return accountFile(QStringLiteral("dm_vault_"), accountId);
}

QJsonObject LocalVault::readJson(const QString& path) {
    QFile f(path);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) return QJsonObject();
    const QByteArray raw = f.readAll();
    f.close();
    return QJsonDocument::fromJson(raw).object();
}

void LocalVault::writeJsonAtomically(const QString& path, const QJsonObject& obj) {
    QDir().mkpath(QFileInfo(path).absolutePath());

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        throw std::runtime_error("Failed to open for writing: " + path.toStdString());

    f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    if (!f.commit())
        throw std::runtime_error("Failed to write: " + path.toStdString());

    // Sealed or not, nothing under the data directory is anyone else's to read.
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
}

QStringList LocalVault::storeFilesFor(const QString& accountId) {
    QDir dir(dataDir());
    // The id goes into name filters below; only one with no wildcard in it.
    if (!dir.exists() || !isAccountId(accountId)) return {};

    // dm_session_ and dm_history_ carry a peer id after the account id, so
    // these have to be prefix matches rather than exact names.
    const QStringList patterns = {
        QStringLiteral("dm_identity_%1.json").arg(accountId),
        QStringLiteral("dm_prekeys_%1.json").arg(accountId),
        QStringLiteral("dm_peers_%1.json").arg(accountId),
        QStringLiteral("dm_unread_%1.json").arg(accountId),
        QStringLiteral("dm_session_%1_*.json").arg(accountId),
        QStringLiteral("dm_history_%1_*.json").arg(accountId),
    };

    QStringList out;
    for (const QString& name : dir.entryList(patterns, QDir::Files))
        out << dir.absoluteFilePath(name);
    return out;
}

bool LocalVault::isLegacyEnvelope(const QJsonObject& obj) {
    // The vault-era envelope has no salt: the master key is not stretched from
    // anything, so there is nothing to salt.
    return obj.contains("salt");
}

int LocalVault::migrateLegacyFiles(const QString& accountId,
                                   const QStringList& secrets,
                                   const QByteArray& masterKey)
{
    int discarded = 0;
    const QString suffix = QStringLiteral(".unreadable-")
                         + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddhhmmss"));

    for (const QString& path : storeFilesFor(accountId)) {
        QJsonObject obj = readJson(path);
        if (obj.isEmpty() || !isLegacyEnvelope(obj)) continue;

        const QByteArray salt = b64(obj, "salt");
        QByteArray plain;

        if (salt.size() == crypto_pwhash_SALTBYTES) {
            for (const QString& secret : secrets) {
                if (secret.isEmpty()) continue;
                QByteArray legacyKey = deriveWrappingKey(secret, salt);
                try {
                    plain = open(legacyKey, obj);
                } catch (const std::exception&) {
                    // Not this secret; maybe the next.
                }
                sodium_memzero(legacyKey.data(), static_cast<size_t>(legacyKey.size()));
                if (!plain.isEmpty()) break;
            }
        }

        if (plain.isEmpty()) {
            // Sealed under a password that no longer exists here. Moved out of
            // the way, not deleted: someone who has that password can still
            // open it.
            qWarning() << "LocalVault: setting aside unreadable" << QFileInfo(path).fileName();
            if (!QFile::rename(path, path + suffix))
                qWarning() << "LocalVault: could not set aside" << QFileInfo(path).fileName();
            ++discarded;
            continue;
        }

        // Re-seal in place: only salt, nonce and cipher are replaced, so whatever the
        // store keeps in the clear alongside them survives.
        const QJsonObject envelope = seal(masterKey, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

        obj.remove("salt");
        obj["nonce"]  = envelope["nonce"];
        obj["cipher"] = envelope["cipher"];

        try {
            writeJsonAtomically(path, obj);
        } catch (const std::exception& e) {
            // Leave the original in place: it is still readable the old way,
            // and the next unlock will try again.
            qWarning() << "LocalVault: could not migrate" << QFileInfo(path).fileName() << ":" << e.what();
        }
    }

    return discarded;
}

// --- Key derivation ---

QJsonObject LocalVault::makeWrap(const QByteArray& masterKey, const QString& secret, const char* type) {
    QByteArray salt(crypto_pwhash_SALTBYTES, 0);
    randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));

    QByteArray wrappingKey = deriveWrappingKey(secret, salt);
    QJsonObject wrap = seal(wrappingKey, masterKey);
    sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));

    wrap["type"] = QLatin1String(type);
    wrap["salt"] = toB64(salt);
    return wrap;
}

QByteArray LocalVault::openWrapOfType(const QJsonObject& vault, const char* type,
                                      const QString& secret, int* indexOut)
{
    const QJsonArray wraps = vault["wraps"].toArray();
    for (int i = 0; i < wraps.size(); ++i) {
        const QJsonObject wrap = wraps.at(i).toObject();
        if (wrap["type"].toString() != QLatin1String(type)) continue;

        const QByteArray salt = b64(wrap, "salt");
        if (salt.size() != crypto_pwhash_SALTBYTES) continue;

        QByteArray wrappingKey = deriveWrappingKey(secret, salt);
        QByteArray masterKey;
        try {
            masterKey = open(wrappingKey, wrap);
        } catch (const std::exception&) {
            // Wrong secret for this wrap; try the next one of the same type.
        }
        sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));

        if (masterKey.size() == crypto_secretbox_KEYBYTES) {
            if (indexOut) *indexOut = i;
            return masterKey;
        }
        if (!masterKey.isEmpty())
            sodium_memzero(masterKey.data(), static_cast<size_t>(masterKey.size()));
    }
    return QByteArray();
}

void LocalVault::replacePasswordWrap(QJsonObject& vault, const QByteArray& masterKey,
                                     const QString& newSecret)
{
    // Backup wraps seal the same master key and survive a password change, which
    // is what keeps an old backup code working.
    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() != QLatin1String(kWrapPassword))
            kept.push_back(v);
    }
    kept.push_back(makeWrap(masterKey, newSecret, kWrapPassword));

    vault["version"] = kVaultVersion;
    vault["wraps"]   = kept;
}

QByteArray LocalVault::deriveWrappingKey(const QString& secret, const QByteArray& salt) {
    QByteArray key(crypto_secretbox_KEYBYTES, 0);
    QByteArray secretBytes = secret.toUtf8();

    const int rc = crypto_pwhash(
        reinterpret_cast<unsigned char*>(key.data()), static_cast<unsigned long long>(key.size()),
        secretBytes.constData(), static_cast<unsigned long long>(secretBytes.size()),
        reinterpret_cast<const unsigned char*>(salt.constData()),
        crypto_pwhash_OPSLIMIT_INTERACTIVE,
        crypto_pwhash_MEMLIMIT_INTERACTIVE,
        crypto_pwhash_ALG_DEFAULT
    );
    sodium_memzero(secretBytes.data(), static_cast<size_t>(secretBytes.size()));

    if (rc != 0)
        throw std::runtime_error("Argon2id key derivation failed (out of memory?)");

    return key;
}

} // namespace synapsys::network
