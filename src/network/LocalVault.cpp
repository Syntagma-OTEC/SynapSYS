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
#include <QMutex>
#include <QMutexLocker>
#include <stdexcept>

using synapsys::utils::appDataDir;

namespace synapsys::network {

namespace {
    constexpr int   kVaultVersion = 2;
    constexpr auto  kWrapPassword = "password";
    constexpr auto  kWrapBackup   = "backup";
    constexpr auto  kWrapDevice   = "device";

    // Versioned, so a future change to the derivation is distinguishable rather
    // than silently producing wraps that no longer open.
    constexpr auto  kBackupDomain = "synapsys-dm-vault-backup-v1";
    constexpr auto  kDeviceDomain = "synapsys-dm-vault-device-v1";

    // A password is the one secret here a person chose, so its wrap costs the
    // most to guess. A backup code and a device key are random already, and a
    // vault holds ten of the codes; they keep the lighter setting.
    constexpr unsigned long long kPasswordOps = crypto_pwhash_OPSLIMIT_MODERATE;
    constexpr size_t             kPasswordMem = crypto_pwhash_MEMLIMIT_MODERATE;
    constexpr unsigned long long kBackupOps   = crypto_pwhash_OPSLIMIT_INTERACTIVE;
    constexpr size_t             kBackupMem   = crypto_pwhash_MEMLIMIT_INTERACTIVE;

    QByteArray b64(const QJsonObject& obj, const char* key) {
        return QByteArray::fromBase64(obj[QLatin1String(key)].toString().toLatin1());
    }

    QString toB64(const QByteArray& raw) {
        return QString::fromLatin1(raw.toBase64());
    }

    /**
     * @brief Held around every read-modify-write of a vault file.
     *
     * Opening and wrapping run on worker threads now (Argon2id holds a thread
     * for a good part of a second), and two of them, or one and the UI
     * thread, must not each write the file back without the other's change.
     */
    QMutex& vaultFileLock() {
        static QMutex lock;
        return lock;
    }

    /** @brief How many password wraps a vault holds. */
    int passwordWrapCount(const QJsonObject& vault) {
        int n = 0;
        for (const QJsonValue& v : vault["wraps"].toArray())
            if (v.toObject()["type"].toString() == QLatin1String(kWrapPassword)) ++n;
        return n;
    }
}

// --- Unlocking ---

LocalVault::Unlocked LocalVault::unlock(const QString& accountId, const QString& storageSecret,
                                        const QString& serverTag, bool eraseUnreadable) {
    if (!isAccountId(accountId)) throw std::invalid_argument("LocalVault: account id is not shaped like one");

    const QMutexLocker locked(&vaultFileLock());
    Unlocked result;
    const QString path = vaultPathFor(accountId);

    if (QFile::exists(path)) {
        QJsonObject vault = readJson(path);
        bool outdated = false;
        int opened = -1;
        result.masterKey = openWrapOfType(vault, kWrapPassword, storageSecret, &opened, &outdated);
        if (result.masterKey.size() == crypto_secretbox_KEYBYTES) {
            // A password change whose answer never came leaves two password
            // wraps. The server has just taken this password, so it is the
            // one: the other goes, and no longer opens the vault.
            if (!outdated && passwordWrapCount(vault) > 1) {
                QJsonArray kept;
                const QJsonArray wraps = vault["wraps"].toArray();
                for (int i = 0; i < wraps.size(); ++i)
                    if (i == opened || wraps.at(i).toObject()["type"].toString() != QLatin1String(kWrapPassword))
                        kept.push_back(wraps.at(i));
                vault["wraps"] = kept;
                try {
                    writeJsonAtomically(path, vault);
                } catch (const std::exception& e) {
                    qWarning() << "LocalVault: could not drop a stale password wrap:" << e.what();
                }
            }

            // Made under a lighter setting than today's: wrapped again under
            // this one, now that the password is at hand. Not fatal if it
            // cannot be written; the old wrap still opens. Replacing it drops
            // any other password wrap too.
            if (outdated) {
                try {
                    replacePasswordWrap(vault, result.masterKey, storageSecret);
                    writeJsonAtomically(path, vault);
                } catch (const std::exception& e) {
                    qWarning() << "LocalVault: could not re-wrap under the current setting:" << e.what();
                }
            }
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

        // The account was erased by its Apoptosis Code: the vault was made
        // since under the other of the two that sign in to it, and holds
        // nothing worth keeping. Erased, so nothing is left lying about.
        if (eraseUnreadable) {
            eraseLocked(accountId);
            result.reset = true;
            result.erased = true;
        } else {
            // Counted before the move and excluding the vault, since this number is
            // shown to the user as conversations lost.
            result.discarded = static_cast<int>(storeFilesFor(accountId).size());
            setAside(accountId);
            result.reset = true;
        }
    }

    // Fresh vault - either first use on this device, or the reset above.
    result.masterKey = QByteArray(crypto_secretbox_KEYBYTES, 0);
    randombytes_buf(result.masterKey.data(), static_cast<size_t>(result.masterKey.size()));

    QJsonArray wraps;
    wraps.push_back(makeWrap(result.masterKey, storageSecret, kWrapPassword, kPasswordOps, kPasswordMem));

    // Bound to its server from the start; see serverTag().
    QJsonObject vault;
    vault["version"] = kVaultVersion;
    vault["wraps"]   = wraps;
    vault["server"]  = serverTag;

    QDir().mkpath(QFileInfo(path).absolutePath());
    writeJsonAtomically(path, vault);
    return result;
}

void LocalVault::rekey(const QString& accountId, const QString& oldSecret, const QString& newSecret) {
    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (!QFile::exists(path))
        throw std::runtime_error("No vault to re-key for this account");

    QJsonObject vault = readJson(path);

    QByteArray masterKey = openWrapOfType(vault, kWrapPassword, oldSecret);
    if (masterKey.size() != crypto_secretbox_KEYBYTES)
        throw std::runtime_error("Current password does not open the local vault");

    replacePasswordWrap(vault, masterKey, newSecret);
    sodium_memzero(masterKey.data(), static_cast<size_t>(masterKey.size()));
    writeJsonAtomically(path, vault);
}

QString LocalVault::addPasswordWrap(const QString& accountId, const QByteArray& masterKey, const QString& newSecret) {
    if (masterKey.size() != crypto_secretbox_KEYBYTES || newSecret.isEmpty())
        throw std::invalid_argument("LocalVault: no master key or no secret to wrap under");

    // The slow part first, outside the lock.
    const QJsonObject wrap = makeWrap(masterKey, newSecret, kWrapPassword, kPasswordOps, kPasswordMem);

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path))
        throw std::runtime_error("No vault to add a password wrap to");

    QJsonObject vault = readJson(path);
    QJsonArray wraps = vault["wraps"].toArray();
    wraps.push_back(wrap);
    vault["version"] = kVaultVersion;
    vault["wraps"]   = wraps;
    writeJsonAtomically(path, vault);
    return wrap["salt"].toString();
}

void LocalVault::settlePasswordWrap(const QString& accountId, const QString& wrapId, bool keep) {
    if (wrapId.isEmpty()) return;

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return;

    QJsonObject vault = readJson(path);
    const QJsonArray wraps = vault["wraps"].toArray();

    // Only ever between the two: a wrap that is not there settles nothing,
    // and the last password wrap is never the one removed.
    bool found = false;
    for (const QJsonValue& v : wraps) {
        const QJsonObject w = v.toObject();
        if (w["type"].toString() == QLatin1String(kWrapPassword) && w["salt"].toString() == wrapId) found = true;
    }
    if (!found || passwordWrapCount(vault) < 2) return;

    QJsonArray kept;
    for (const QJsonValue& v : wraps) {
        const QJsonObject w = v.toObject();
        const bool password = w["type"].toString() == QLatin1String(kWrapPassword);
        const bool isIt = password && w["salt"].toString() == wrapId;
        if (!password || isIt == keep) kept.push_back(v);
    }

    vault["wraps"] = kept;
    writeJsonAtomically(path, vault);
}

QByteArray LocalVault::openWithPassword(const QString& accountId, const QString& storageSecret) {
    if (!isAccountId(accountId) || storageSecret.isEmpty()) return {};

    QJsonObject vault;
    {
        const QMutexLocker locked(&vaultFileLock());
        const QString path = vaultPathFor(accountId);
        if (!QFile::exists(path)) return {};
        vault = readJson(path);
    }

    // Read and left as it is: a wrong password here is only a wrong password.
    QByteArray masterKey = openWrapOfType(vault, kWrapPassword, storageSecret, nullptr, nullptr);
    if (masterKey.size() == crypto_secretbox_KEYBYTES) return masterKey;

    if (!masterKey.isEmpty()) sodium_memzero(masterKey.data(), static_cast<size_t>(masterKey.size()));
    return {};
}

// --- The device wrap ---

QByteArray LocalVault::unlockWithDeviceKey(const QString& accountId, const QByteArray& deviceKey) {
    if (!isAccountId(accountId) || deviceKey.size() != kDeviceKeyBytes) return {};

    const QString path = vaultPathFor(accountId);
    if (!QFile::exists(path)) return {};

    // Never sets anything aside, nor starts a vault: without the password
    // there would be no password wrap, and the next login would lose it all.
    QByteArray wrappingKey = deviceWrappingKey(deviceKey);
    QByteArray masterKey;
    for (const QJsonValue& v : readJson(path)["wraps"].toArray()) {
        const QJsonObject wrap = v.toObject();
        if (wrap["type"].toString() != QLatin1String(kWrapDevice)) continue;

        try {
            masterKey = open(wrappingKey, wrap);
        } catch (const std::exception&) {
            // Another device key's, or a damaged one.
        }
        if (masterKey.size() == crypto_secretbox_KEYBYTES) break;
        masterKey.clear();
    }

    sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));
    return masterKey;
}

void LocalVault::setDeviceWrap(const QString& accountId, const QByteArray& masterKey, const QByteArray& deviceKey) {
    if (deviceKey.size() != kDeviceKeyBytes || masterKey.size() != crypto_secretbox_KEYBYTES)
        throw std::invalid_argument("LocalVault: device key or master key of the wrong size");

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path))
        throw std::runtime_error("No vault to add a device wrap to");

    QJsonObject vault = readJson(path);

    // One remembered login at a time, so one device wrap.
    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() != QLatin1String(kWrapDevice))
            kept.push_back(v);
    }

    QByteArray wrappingKey = deviceWrappingKey(deviceKey);
    QJsonObject wrap = seal(wrappingKey, masterKey);
    sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));
    wrap["type"] = QLatin1String(kWrapDevice);
    kept.push_back(wrap);

    vault["version"] = kVaultVersion;
    vault["wraps"]   = kept;
    writeJsonAtomically(path, vault);
}

void LocalVault::removeDeviceWrap(const QString& accountId) {
    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return;

    QJsonObject vault = readJson(path);
    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() != QLatin1String(kWrapDevice))
            kept.push_back(v);
    }

    // Nothing to write for a vault that had none.
    if (kept.size() == vault["wraps"].toArray().size()) return;

    vault["wraps"] = kept;
    writeJsonAtomically(path, vault);
}

bool LocalVault::hasDeviceWrap(const QString& accountId) {
    for (const QJsonValue& v : readJson(vaultPathFor(accountId))["wraps"].toArray()) {
        if (v.toObject()["type"].toString() == QLatin1String(kWrapDevice)) return true;
    }
    return false;
}

QByteArray LocalVault::newDeviceKey() {
    QByteArray key(kDeviceKeyBytes, 0);
    randombytes_buf(key.data(), static_cast<size_t>(key.size()));
    return key;
}

// --- Backup-code wraps ---

QString LocalVault::backupCodeSecret(const QString& code) {
    // In the one form a code is checked in, however it was typed. Anything
    // that is not a code has no secret, so it opens nothing.
    const QString normalizedCode = synapsys::auth::normalizedBackupCode(code);
    if (normalizedCode.isEmpty()) return QString();
    const QByteArray normalized = normalizedCode.toUtf8();

    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(QByteArrayLiteral(kBackupDomain));
    h.addData(normalized);
    return QString::fromLatin1(h.result().toHex());
}

void LocalVault::setBackupCodeWraps(const QString& accountId,
                                    const QByteArray& masterKey,
                                    const QStringList& codes)
{
    // The slow part first, outside the lock: a derivation per code.
    QJsonArray made;
    for (const QString& code : codes) {
        const QString secret = backupCodeSecret(code);
        if (secret.isEmpty()) continue;
        made.push_back(makeWrap(masterKey, secret, kWrapBackup, kBackupOps, kBackupMem));
    }

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (!QFile::exists(path))
        throw std::runtime_error("No vault to add backup-code wraps to");

    QJsonObject vault = readJson(path);

    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() != QLatin1String(kWrapBackup))
            kept.push_back(v);
    }
    for (const QJsonValue& w : made) kept.push_back(w);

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
    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (!QFile::exists(path))
        throw std::runtime_error("No vault on this device for that account");

    QJsonObject vault = readJson(path);

    const QString secret = backupCodeSecret(code);
    if (secret.isEmpty())
        throw std::runtime_error("That is not a backup code");

    int usedIndex = -1;
    QByteArray masterKey = openWrapOfType(vault, kWrapBackup, secret, &usedIndex);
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

    const QMutexLocker locked(&vaultFileLock());
    return purgeLocked(accountId);
}

int LocalVault::purgeLocked(const QString& accountId) {
    int removed = 0;
    for (const QString& f : storeFilesFor(accountId)) {
        if (QFile::remove(f)) ++removed;
    }

    if (QFile::remove(vaultPathFor(accountId))) ++removed;

    // What setAside() kept goes too: deleting the account's DM material
    // means the copies an old password still opens as well.
    for (const QString& f : storeFilesFor(accountId, true)) {
        if (QFile::remove(f)) ++removed;
    }

    // Kept apart in folders of their own, and as unreadable without the
    // master key as the rest: DM images, whose keys were in the history,
    // and GIF favourites, sealed under the key itself. Set-aside ones too.
    for (const QString& sub : { QStringLiteral("attachments/dm"), QStringLiteral("gifs") }) {
        QDir dir(accountFolder(sub, accountId));
        if (insideDataDir(dir) && dir.exists() && dir.removeRecursively()) ++removed;

        QDir parent(dataDir() + QLatin1Char('/') + sub);
        if (!parent.exists()) continue;
        const QStringList asideFolders = parent.entryList({ accountId + QStringLiteral(".unreadable-*") },
                                                          QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& name : asideFolders) {
            QDir aside(parent.absoluteFilePath(name));
            if (insideDataDir(aside) && aside.removeRecursively()) ++removed;
        }
    }

    return removed;
}

int LocalVault::eraseAccount(const QString& accountId) {
    if (!isAccountId(accountId)) return 0;

    const QMutexLocker locked(&vaultFileLock());
    return eraseLocked(accountId);
}

int LocalVault::eraseLocked(const QString& accountId) {
    int removed = purgeLocked(accountId);

    // Every store is a file named "<what>_<account>.json", or with a peer
    // after the account; set-aside copies carry a suffix after that.
    QDir dir(dataDir());
    if (!dir.exists()) return removed;
    const QStringList patterns = {
        QStringLiteral("*_%1.json").arg(accountId),
        QStringLiteral("*_%1.json.*").arg(accountId),
        QStringLiteral("*_%1_*.json").arg(accountId),
        QStringLiteral("*_%1_*.json.*").arg(accountId),
    };
    for (const QString& name : dir.entryList(patterns, QDir::Files))
        if (QFile::remove(dir.absoluteFilePath(name))) ++removed;
    return removed;
}

bool LocalVault::holdsAnythingFor(const QString& accountId) {
    if (!isAccountId(accountId)) return false;

    const QMutexLocker locked(&vaultFileLock());
    if (QFile::exists(vaultPathFor(accountId))) return true;
    for (const QString& f : storeFilesFor(accountId))
        if (QFile::exists(f)) return true;

    const QDir dir(dataDir());
    const QStringList patterns = {
        QStringLiteral("*_%1.json").arg(accountId),
        QStringLiteral("*_%1.json.*").arg(accountId),
        QStringLiteral("*_%1_*.json").arg(accountId),
        QStringLiteral("*_%1_*.json.*").arg(accountId),
    };
    return dir.exists() && !dir.entryList(patterns, QDir::Files).isEmpty();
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
    // makes, 32 upper-case hex digits, so nothing that means anything to a
    // path or a wildcard ever reaches the disk. One case only: the same id in
    // another case would name other files on a case-sensitive disk, and a
    // fresh vault would follow.
    // Never all zeros: that one is the personal notes' own (PersonalNotes::kNotesOwner). Handed out by a server,
    // its files would be the notebooks, and erasing that account would erase them.
    static const QRegularExpression shape(QStringLiteral("\\A[0-9A-F]{32}\\z"));
    static const QString reserved(32, QLatin1Char('0'));
    return accountId != reserved && shape.match(accountId).hasMatch();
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

QStringList LocalVault::storeFilesFor(const QString& accountId, bool setAsideCopies) {
    QDir dir(dataDir());
    // The id goes into name filters below; only one with no wildcard in it.
    if (!dir.exists() || !isAccountId(accountId)) return {};

    // dm_session_ and dm_history_ carry a peer id after the account id, so
    // these have to be prefix matches rather than exact names.
    QStringList patterns = {
        QStringLiteral("dm_identity_%1.json").arg(accountId),
        QStringLiteral("dm_prekeys_%1.json").arg(accountId),
        QStringLiteral("dm_peers_%1.json").arg(accountId),
        QStringLiteral("dm_unread_%1.json").arg(accountId),
        QStringLiteral("dm_session_%1_*.json").arg(accountId),
        QStringLiteral("dm_history_%1_*.json").arg(accountId),

        // Sealed under the same master key, so what it no longer opens
        // goes aside with the rest and is not written over by an empty one.
        QStringLiteral("saved_messages_%1.json").arg(accountId),
        QStringLiteral("member_notes_%1.json").arg(accountId),
        QStringLiteral("favourite_channels_%1.json").arg(accountId),
        QStringLiteral("notify_settings_%1.json").arg(accountId),
    };

    // What setAside() renamed, the vault among it.
    if (setAsideCopies) {
        patterns << QStringLiteral("dm_vault_%1.json").arg(accountId);
        for (QString& pattern : patterns) pattern += QStringLiteral(".unreadable-*");
    }

    QStringList out;
    for (const QString& name : dir.entryList(patterns, QDir::Files))
        out << dir.absoluteFilePath(name);
    return out;
}

// --- Key derivation ---

QJsonObject LocalVault::makeWrap(const QByteArray& masterKey, const QString& secret, const char* type,
                                 unsigned long long opsLimit, size_t memLimit)
{
    QByteArray salt(crypto_pwhash_SALTBYTES, 0);
    randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));

    QByteArray wrappingKey = deriveWrappingKey(secret, salt, opsLimit, memLimit);
    QJsonObject wrap = seal(wrappingKey, masterKey);
    sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));

    // The setting goes with the wrap, so a later version can raise it and
    // still open what this one made.
    wrap["type"] = QLatin1String(type);
    wrap["salt"] = toB64(salt);
    wrap["ops"]  = static_cast<double>(opsLimit);
    wrap["mem"]  = static_cast<double>(memLimit);
    return wrap;
}

bool LocalVault::wrapCost(const QJsonObject& wrap, unsigned long long& opsLimit, size_t& memLimit) {
    // A wrap from before the setting was stored was made under the light one.
    if (!wrap.contains("ops") && !wrap.contains("mem")) {
        opsLimit = crypto_pwhash_OPSLIMIT_INTERACTIVE;
        memLimit = crypto_pwhash_MEMLIMIT_INTERACTIVE;
        return true;
    }

    // The file is this device's own, but a setting far beyond any made here
    // would stall the login on it: no lighter than the light one, no heavier
    // than the heaviest libsodium names.
    const double ops = wrap["ops"].toDouble(-1);
    const double mem = wrap["mem"].toDouble(-1);
    if (ops < crypto_pwhash_OPSLIMIT_INTERACTIVE || ops > crypto_pwhash_OPSLIMIT_SENSITIVE) return false;
    if (mem < crypto_pwhash_MEMLIMIT_INTERACTIVE || mem > crypto_pwhash_MEMLIMIT_SENSITIVE) return false;

    opsLimit = static_cast<unsigned long long>(ops);
    memLimit = static_cast<size_t>(mem);
    return true;
}

QByteArray LocalVault::openWrapOfType(const QJsonObject& vault, const char* type,
                                      const QString& secret, int* indexOut, bool* outdatedOut)
{
    const QJsonArray wraps = vault["wraps"].toArray();
    for (int i = 0; i < wraps.size(); ++i) {
        const QJsonObject wrap = wraps.at(i).toObject();
        if (wrap["type"].toString() != QLatin1String(type)) continue;

        const QByteArray salt = b64(wrap, "salt");
        if (salt.size() != crypto_pwhash_SALTBYTES) continue;

        unsigned long long opsLimit = 0;
        size_t memLimit = 0;
        if (!wrapCost(wrap, opsLimit, memLimit)) continue;

        QByteArray wrappingKey = deriveWrappingKey(secret, salt, opsLimit, memLimit);
        QByteArray masterKey;
        try {
            masterKey = open(wrappingKey, wrap);
        } catch (const std::exception&) {
            // Wrong secret for this wrap; try the next one of the same type.
        }
        sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));

        if (masterKey.size() == crypto_secretbox_KEYBYTES) {
            if (indexOut) *indexOut = i;
            if (outdatedOut && QLatin1String(type) == QLatin1String(kWrapPassword))
                *outdatedOut = opsLimit < kPasswordOps || memLimit < kPasswordMem;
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

    kept.push_back(makeWrap(masterKey, newSecret, kWrapPassword, kPasswordOps, kPasswordMem));

    vault["version"] = kVaultVersion;
    vault["wraps"]   = kept;
}

QByteArray LocalVault::deriveWrappingKey(const QString& secret, const QByteArray& salt,
                                         unsigned long long opsLimit, size_t memLimit)
{
    QByteArray key(crypto_secretbox_KEYBYTES, 0);
    QByteArray secretBytes = secret.toUtf8();

    const int rc = crypto_pwhash(
        reinterpret_cast<unsigned char*>(key.data()), static_cast<unsigned long long>(key.size()),
        secretBytes.constData(), static_cast<unsigned long long>(secretBytes.size()),
        reinterpret_cast<const unsigned char*>(salt.constData()),
        opsLimit,
        memLimit,
        crypto_pwhash_ALG_ARGON2ID13
    );
    sodium_memzero(secretBytes.data(), static_cast<size_t>(secretBytes.size()));

    if (rc != 0)
        throw std::runtime_error("Argon2id key derivation failed (out of memory?)");

    return key;
}

QByteArray LocalVault::deviceWrappingKey(const QByteArray& deviceKey) {
    // The device key is random, so no stretching: a keyed hash under a
    // domain of its own, so it is never the very key another use has.
    QByteArray key(crypto_secretbox_KEYBYTES, 0);
    const QByteArray domain(kDeviceDomain);
    crypto_generichash(
        reinterpret_cast<unsigned char*>(key.data()), static_cast<size_t>(key.size()),
        reinterpret_cast<const unsigned char*>(domain.constData()), static_cast<unsigned long long>(domain.size()),
        reinterpret_cast<const unsigned char*>(deviceKey.constData()), static_cast<size_t>(deviceKey.size())
    );
    return key;
}

} // namespace synapsys::network
