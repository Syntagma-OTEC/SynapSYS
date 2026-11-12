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
#include <QRecursiveMutex>
#include <QScopeGuard>
#include <functional>
#include <QHash>
#include <QSet>
#include <algorithm>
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
    constexpr auto  kKeyIdDomain  = "SynapSYS/vault/key-id/v1";

    // A rotation keeps the keys it replaced until every file is sealed again.
    // Another one meanwhile adds to them; past this many, a new one waits.
    constexpr int   kMaxOldKeys = 16;

    // Never more than this read back from a vault, whatever it holds.
    constexpr int   kMaxStoredOldKeys = 64;

    // Password changes made while none was answered, each with its own key.
    constexpr int   kMaxPending = 4;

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

    void wipe(QByteArray& bytes) {
        if (!bytes.isEmpty()) {
            bytes.detach();
            sodium_memzero(bytes.data(), static_cast<size_t>(bytes.size()));
        }
        bytes.clear();
    }

    void wipe(QList<QByteArray>& keys) {
        for (QByteArray& key : keys) wipe(key);
        keys.clear();
    }

    /**
     * @brief The keys a session holds, by id, and which key replaced which.
     *
     * A file names the key it is sealed under, and opens under it from here
     * whichever key the store asking for it holds. Process-wide: the stores
     * are, and their writers run on threads of their own.
     */
    struct KeyRing {
        QMutex lock;
        QHash<QString, QByteArray> keys;     ///< Key id -> key.
        QHash<QString, QString> successor;   ///< Old key id -> id of the key that replaced it.
    };

    KeyRing& ring() {
        static KeyRing r;
        return r;
    }

    /** @brief A held key by id, copied; empty when none is held under it. */
    QByteArray heldKey(const QString& kid) {
        KeyRing& r = ring();
        const QMutexLocker locked(&r.lock);
        const auto it = r.keys.constFind(kid);
        return it == r.keys.constEnd() ? QByteArray() : QByteArray(it->constData(), it->size());
    }

    /** @brief Every held key, copied. */
    QList<QByteArray> heldKeys() {
        KeyRing& r = ring();
        const QMutexLocker locked(&r.lock);
        QList<QByteArray> out;
        for (const QByteArray& key : std::as_const(r.keys)) out.append(QByteArray(key.constData(), key.size()));
        return out;
    }

    /** @brief The id of the key that, through any number of rotations, replaced @p kid; @p kid itself if none. */
    QString newestSuccessor(const KeyRing& r, QString kid) {
        // Each rotation points its old keys at the key it made, so a chain is
        // short; bounded all the same.
        for (int hops = 0; hops < kMaxOldKeys && r.successor.contains(kid); ++hops) kid = r.successor.value(kid);
        return kid;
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
            const QString kid = keyId(result.masterKey);
            bool changed = false;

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
                changed = true;
            }

            // Each such change made a new key. The one this password opens is
            // the vault's from now on, as the answer would have settled it, and
            // the wraps holding the old key go; opened by the old password, no
            // change reached the server, and the new keys go with their wraps.
            const QJsonArray pending = vault.value("pending").toArray();
            if (!pending.isEmpty()) {
                for (const QJsonValue& entry : pending) {
                    if (entry.toObject()["to"].toString() != kid) continue;
                    vault["rotation"] = entry.toObject();
                    dropWrapsNotHolding(vault, kid, { QLatin1String(kWrapBackup), QLatin1String(kWrapDevice) });
                }
                vault.remove("pending");
                changed = true;
            }

            // Made under a lighter setting than today's: wrapped again under
            // this one, now that the password is at hand. Not fatal if it
            // cannot be written; the old wrap still opens. Replacing it drops
            // any other password wrap too.
            if (outdated) {
                try {
                    replacePasswordWrap(vault, result.masterKey, storageSecret);
                    changed = true;
                } catch (const std::exception& e) {
                    qWarning() << "LocalVault: could not re-wrap under the current setting:" << e.what();
                }
            }

            if (changed) {
                try {
                    writeJsonAtomically(path, vault);
                } catch (const std::exception& e) {
                    qWarning() << "LocalVault: could not rewrite the vault after opening it:" << e.what();
                }
            }

            result.oldKeys = openOldKeys(vault.value("rotation").toObject(), result.masterKey);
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

// --- Rotating the master key ---

LocalVault::Rotation LocalVault::beginRotation(const QString& accountId, const QByteArray& currentKey,
                                               const QString& newSecret, bool settled)
{
    if (currentKey.size() != crypto_secretbox_KEYBYTES || newSecret.isEmpty())
        throw std::invalid_argument("LocalVault: no master key or no secret to wrap under");

    Rotation out;
    out.newKey = QByteArray(crypto_secretbox_KEYBYTES, 0);
    randombytes_buf(out.newKey.data(), static_cast<size_t>(out.newKey.size()));

    // The slow part first, outside the lock.
    const QJsonObject wrap = makeWrap(out.newKey, newSecret, kWrapPassword, kPasswordOps, kPasswordMem);
    out.wrapId = wrap["salt"].toString();

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) {
        wipe(out.newKey);
        throw std::runtime_error("No vault to rotate");
    }

    QJsonObject vault = readJson(path);

    // The session's key must be the vault's: one a rotation already replaced
    // would leave what was written since under a key nothing keeps.
    QList<QByteArray> oldKeys{ QByteArray(currentKey.constData(), currentKey.size()) };
    const QJsonObject rotation = vault.value("rotation").toObject();
    if (!rotation.isEmpty()) {
        if (rotation["to"].toString() != keyId(currentKey)) {
            wipe(oldKeys);
            wipe(out.newKey);
            throw std::runtime_error("The session's key is not the vault's current key");
        }
        oldKeys += openOldKeys(rotation, currentKey);
    }
    if (oldKeys.size() > kMaxOldKeys) {
        wipe(oldKeys);
        wipe(out.newKey);
        throw std::runtime_error("Too many rotations still being sealed again");
    }

    // A password change never answered may have reached the server all the
    // same, and only a sign-in with a password tells: its wrap stays. One
    // settled now would drop it, so none is made until then.
    QJsonArray pending = vault.value("pending").toArray();
    if ((settled && !pending.isEmpty()) || pending.size() >= kMaxPending) {
        wipe(oldKeys);
        wipe(out.newKey);
        throw std::runtime_error("A password change is still waiting for its answer");
    }

    QJsonArray wraps = vault["wraps"].toArray();
    wraps.push_back(wrap);
    vault["version"] = kVaultVersion;
    vault["wraps"]   = wraps;

    const QJsonObject entry = makeRotationEntry(out.newKey, oldKeys);
    wipe(oldKeys);

    if (settled) {
        vault["rotation"] = entry;
        dropWrapsNotHolding(vault, keyId(out.newKey),
                            { QLatin1String(kWrapPassword), QLatin1String(kWrapBackup), QLatin1String(kWrapDevice) });
    } else {
        pending.push_back(entry);
        vault["pending"] = pending;
    }

    try {
        writeJsonAtomically(path, vault);
    } catch (...) {
        wipe(out.newKey);
        throw;
    }
    return out;
}

bool LocalVault::settleRotation(const QString& accountId, const QString& wrapId, bool keep) {
    if (wrapId.isEmpty()) return false;

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return false;

    QJsonObject vault = readJson(path);

    // Only the wrap this rotation made settles it, and only its own entry.
    QString kid;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        const QJsonObject w = v.toObject();
        if (w["type"].toString() == QLatin1String(kWrapPassword) && w["salt"].toString() == wrapId)
            kid = w["holds"].toString();
    }
    if (kid.isEmpty()) return false;

    QJsonArray pending = vault.value("pending").toArray();
    qsizetype at = -1;
    for (qsizetype i = 0; i < pending.size(); ++i)
        if (pending.at(i).toObject()["to"].toString() == kid) at = i;
    if (at < 0) return false;

    if (keep) {
        // Taken: the server holds this password, so every other change
        // still waiting goes, with the wraps that held another key.
        vault["rotation"] = pending.at(at).toObject();
        vault.remove("pending");
        dropWrapsNotHolding(vault, kid,
                            { QLatin1String(kWrapPassword), QLatin1String(kWrapBackup), QLatin1String(kWrapDevice) });
    } else {
        // Refused: this one goes, and any other still waiting stays. The
        // last password wrap is never the one removed.
        if (passwordWrapCount(vault) > 1) {
            QJsonArray kept;
            for (const QJsonValue& v : vault["wraps"].toArray()) {
                const QJsonObject w = v.toObject();
                if (w["type"].toString() == QLatin1String(kWrapPassword) && w["salt"].toString() == wrapId) continue;
                kept.push_back(v);
            }
            vault["wraps"] = kept;
        }
        pending.removeAt(at);
        if (pending.isEmpty()) vault.remove("pending");
        else vault["pending"] = pending;
    }

    writeJsonAtomically(path, vault);
    return true;
}

QList<QByteArray> LocalVault::oldKeysFor(const QString& accountId, const QByteArray& currentKey) {
    if (!isAccountId(accountId) || currentKey.size() != crypto_secretbox_KEYBYTES) return {};

    QJsonObject vault;
    {
        const QMutexLocker locked(&vaultFileLock());
        vault = readJson(vaultPathFor(accountId));
    }
    return openOldKeys(vault.value("rotation").toObject(), currentKey);
}

bool LocalVault::finishRotation(const QString& accountId, const QByteArray& currentKey) {
    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return true;

    QJsonObject vault = readJson(path);
    const QJsonObject rotation = vault.value("rotation").toObject();
    if (rotation.isEmpty()) return true;
    if (rotation["to"].toString() != keyId(currentKey)) return false;

    // The old keys were only ever in this entry, sealed under the new one.
    vault.remove("rotation");
    writeJsonAtomically(path, vault);
    return true;
}

bool LocalVault::rotationInProgress(const QString& accountId) {
    if (!isAccountId(accountId)) return false;

    const QMutexLocker locked(&vaultFileLock());
    const QJsonObject vault = readJson(vaultPathFor(accountId));
    return vault.value("rotation").isObject() || !vault.value("pending").toArray().isEmpty();
}

QJsonObject LocalVault::makeRotationEntry(const QByteArray& newKey, const QList<QByteArray>& oldKeys) {
    QJsonArray old;
    for (const QByteArray& key : oldKeys) {
        QJsonObject sealed = sealRaw(newKey, key);
        sealed["kid"] = keyId(key);
        old.push_back(sealed);
    }

    QJsonObject entry;
    entry["to"]  = keyId(newKey);
    entry["old"] = old;
    return entry;
}

QList<QByteArray> LocalVault::openOldKeys(const QJsonObject& entry, const QByteArray& key) {
    if (entry.isEmpty() || key.size() != crypto_secretbox_KEYBYTES || entry["to"].toString() != keyId(key)) return {};

    QList<QByteArray> out;
    for (const QJsonValue& v : entry["old"].toArray()) {
        if (out.size() >= kMaxStoredOldKeys) break;

        QByteArray old;
        try {
            old = openRaw(key, v.toObject());
        } catch (const std::exception&) {
            // Damaged: what is sealed under it stays unread, as it would anyway.
            qWarning() << "LocalVault: an old key in the vault could not be opened.";
        }
        if (old.size() == crypto_secretbox_KEYBYTES) out.append(old);
        else wipe(old);
    }
    return out;
}

void LocalVault::dropWrapsNotHolding(QJsonObject& vault, const QString& kid, const QStringList& types) {
    // A wrap from before key ids holds the key from before the first rotation, never a new one.
    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        const QJsonObject w = v.toObject();
        if (types.contains(w["type"].toString()) && w["holds"].toString() != kid) {
            // Until new codes are wrapped, a code recovers the account and not this device's history.
            if (w["type"].toString() == QLatin1String(kWrapBackup)) vault["codesStale"] = true;
            continue;
        }
        kept.push_back(v);
    }
    vault["wraps"] = kept;
}

bool LocalVault::isCurrentKey(const QJsonObject& vault, const QString& kid) {
    // A rotation names it; otherwise the password wrap holds it, or, from
    // before key ids, says nothing of what it holds.
    const QString rotatedTo = vault.value("rotation").toObject()["to"].toString();
    if (!rotatedTo.isEmpty()) return kid == rotatedTo;

    // A key a change still waiting made is not the vault's yet.
    for (const QJsonValue& entry : vault.value("pending").toArray())
        if (entry.toObject()["to"].toString() == kid) return false;

    // A password wrap from before key ids holds the key from before the
    // first rotation, which is the current one while none has happened.
    bool legacy = false;
    bool anyHolds = false;
    for (const QJsonValue& v : vault.value("wraps").toArray()) {
        const QJsonObject w = v.toObject();
        if (w["type"].toString() != QLatin1String(kWrapPassword)) continue;
        if (!w.contains("holds")) {
            legacy = true;
            continue;
        }
        if (w["holds"].toString() == kid) return true;
        anyHolds = true;
    }
    return legacy || !anyHolds;
}

bool LocalVault::backupCodesStale(const QString& accountId) {
    if (!isAccountId(accountId)) return false;

    const QMutexLocker locked(&vaultFileLock());
    return readJson(vaultPathFor(accountId)).value("codesStale").toBool();
}

bool LocalVault::hasPendingChange(const QString& accountId) {
    if (!isAccountId(accountId)) return false;

    const QMutexLocker locked(&vaultFileLock());
    return !readJson(vaultPathFor(accountId)).value("pending").toArray().isEmpty();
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
    if (!isCurrentKey(vault, keyId(masterKey)))
        throw std::runtime_error("Not the vault's current key");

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

    // Taken: the server holds this password, and no change still waiting does.
    if (keep) vault.remove("pending");
    writeJsonAtomically(path, vault);
}

// --- Key ids and the keys in memory ---

QString LocalVault::keyId(const QByteArray& key) {
    if (key.size() != crypto_secretbox_KEYBYTES) return {};

    static const QByteArray domain(kKeyIdDomain);
    unsigned char out[8];
    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, sizeof(out));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(domain.constData()),
                              static_cast<unsigned long long>(domain.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(key.constData()),
                              static_cast<unsigned long long>(key.size()));
    crypto_generichash_final(&state, out, sizeof(out));
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
}

void LocalVault::holdKeys(const QByteArray& currentKey, const QList<QByteArray>& oldKeys) {
    const QString current = keyId(currentKey);
    if (current.isEmpty()) return;

    KeyRing& r = ring();
    const QMutexLocker locked(&r.lock);
    r.keys.insert(current, QByteArray(currentKey.constData(), currentKey.size()));
    QSet<QString> replaced;
    for (const QByteArray& old : oldKeys) {
        const QString kid = keyId(old);
        if (kid.isEmpty() || kid == current) continue;
        r.keys.insert(kid, QByteArray(old.constData(), old.size()));
        r.successor.insert(kid, current);
        replaced.insert(kid);
    }

    // Flat: what pointed at a key replaced now points at the key that
    // replaced it, so no chain grows with the rotations of a session.
    for (auto it = r.successor.begin(); it != r.successor.end(); ++it)
        if (replaced.contains(it.value())) it.value() = current;

    // Never a loop: the key held now is nobody's old key.
    r.successor.remove(current);
}

void LocalVault::dropKeys(const QList<QByteArray>& keys) {
    KeyRing& r = ring();
    const QMutexLocker locked(&r.lock);
    for (const QByteArray& key : keys) {
        const QString kid = keyId(key);
        if (auto it = r.keys.find(kid); it != r.keys.end()) {
            wipe(*it);
            r.keys.erase(it);
        }
        r.successor.remove(kid);
    }
}

bool LocalVault::isSucceededBy(const QByteArray& key, const QByteArray& newKey) {
    const QString kid = keyId(key);
    const QString newKid = keyId(newKey);
    if (kid.isEmpty() || newKid.isEmpty()) return false;
    if (kid == newKid) return true;

    KeyRing& r = ring();
    const QMutexLocker locked(&r.lock);
    return newestSuccessor(r, kid) == newKid;
}

bool LocalVault::removeFile(const QString& path) {
    const QMutexLocker locked(&fileLock(path));
    return QFile::remove(path);
}

void LocalVault::releaseOldKeys(const QByteArray& currentKey) {
    const QString current = keyId(currentKey);
    if (current.isEmpty()) return;

    KeyRing& r = ring();
    const QMutexLocker locked(&r.lock);
    for (auto it = r.keys.begin(); it != r.keys.end();) {
        if (it.key() != current && newestSuccessor(r, it.key()) == current) {
            wipe(*it);
            it = r.keys.erase(it);
        } else {
            ++it;
        }
    }
}

void LocalVault::forgetKeys() {
    KeyRing& r = ring();
    const QMutexLocker locked(&r.lock);
    for (QByteArray& key : r.keys) wipe(key);
    r.keys.clear();
    r.successor.clear();
}

QByteArray LocalVault::sealingKey(const QByteArray& key) {
    const QString kid = keyId(key);
    if (kid.isEmpty()) return key;

    KeyRing& r = ring();
    const QMutexLocker locked(&r.lock);
    const QString newest = newestSuccessor(r, kid);
    if (newest == kid) return key;

    const auto it = r.keys.constFind(newest);
    return it == r.keys.constEnd() ? key : QByteArray(it->constData(), it->size());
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
            masterKey = openRaw(wrappingKey, wrap);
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

    // Always the vault's current key: one a rotation replaced opens nothing
    // written since.
    QByteArray key = sealingKey(masterKey);
    if (!isCurrentKey(vault, keyId(key))) {
        wipe(key);
        throw std::runtime_error("Not the vault's current key");
    }

    QByteArray wrappingKey = deviceWrappingKey(deviceKey);
    QJsonObject wrap = sealRaw(wrappingKey, key);
    sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));
    wrap["type"]  = QLatin1String(kWrapDevice);
    wrap["holds"] = keyId(key);
    wipe(key);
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
    // Always the vault's current key, as for the device wrap. A rotation
    // that ended while the codes were being wrapped has a key that replaced
    // this one: wrapped again under that, once.
    for (int attempt = 0; attempt < 2; ++attempt) {
        // The slow part first, outside the lock: a derivation per code.
        QByteArray key = sealingKey(masterKey);
        QJsonArray made;
        for (const QString& code : codes) {
            const QString secret = backupCodeSecret(code);
            if (secret.isEmpty()) continue;
            made.push_back(makeWrap(key, secret, kWrapBackup, kBackupOps, kBackupMem));
        }
        const QString kid = keyId(key);
        wipe(key);

        const QMutexLocker locked(&vaultFileLock());
        const QString path = vaultPathFor(accountId);
        if (!QFile::exists(path))
            throw std::runtime_error("No vault to add backup-code wraps to");

        QJsonObject vault = readJson(path);
        if (!isCurrentKey(vault, kid)) continue;

        QJsonArray kept;
        for (const QJsonValue& v : vault["wraps"].toArray()) {
            if (v.toObject()["type"].toString() != QLatin1String(kWrapBackup))
                kept.push_back(v);
        }
        for (const QJsonValue& w : made) kept.push_back(w);

        vault["version"] = kVaultVersion;
        vault["wraps"]   = kept;
        vault.remove("codesStale");
        writeJsonAtomically(path, vault);
        return;
    }
    throw std::runtime_error("Not the vault's current key");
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

    QByteArray masterKey = openWrapOfType(vault, kWrapBackup, secret);
    if (masterKey.size() != crypto_secretbox_KEYBYTES)
        throw std::runtime_error("No backup-code wrap on this device matches that code");

    // Replaced, as at a password change, and settled at once: the server has
    // taken the new password. The key the code opened, and the old keys of a
    // rotation still running, stay in the vault until everything is sealed
    // again under the new one.
    QList<QByteArray> oldKeys{ masterKey };
    oldKeys += openOldKeys(vault.value("rotation").toObject(), masterKey);
    // Every one of them: what is still sealed under the oldest is read with it.
    while (oldKeys.size() > kMaxStoredOldKeys) {
        wipe(oldKeys.last());
        oldKeys.removeLast();
    }
    wipe(masterKey);

    QByteArray newKey(crypto_secretbox_KEYBYTES, 0);
    randombytes_buf(newKey.data(), static_cast<size_t>(newKey.size()));

    // Every password, backup-code and device wrap holds the old key, the spent
    // code's among them: none of them opens the vault any more.
    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        const QString type = v.toObject()["type"].toString();
        if (type == QLatin1String(kWrapPassword) || type == QLatin1String(kWrapBackup)
            || type == QLatin1String(kWrapDevice))
            continue;
        kept.push_back(v);
    }
    kept.push_back(makeWrap(newKey, newStorageSecret, kWrapPassword, kPasswordOps, kPasswordMem));

    vault["version"]  = kVaultVersion;
    vault["wraps"]    = kept;
    vault["rotation"] = makeRotationEntry(newKey, oldKeys);
    vault.remove("pending");
    wipe(oldKeys);
    wipe(newKey);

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

namespace {
    /** @brief The account's files and folders a removed device gives up: all but the vault and the device file. */
    QStringList relinkableMaterial(const QString& dataDirPath, const QString& accountId, QStringList* folders) {
        QDir dir(dataDirPath);
        QStringList files;
        if (dir.exists()) {
            const QStringList patterns = {
                QStringLiteral("*_%1.json").arg(accountId),
                QStringLiteral("*_%1.json.*").arg(accountId),
                QStringLiteral("*_%1_*.json").arg(accountId),
                QStringLiteral("*_%1_*.json.*").arg(accountId),
            };
            const QString vault = QStringLiteral("dm_vault_%1.json").arg(accountId);
            const QString device = QStringLiteral("dm_device_%1.json").arg(accountId);
            for (const QString& name : dir.entryList(patterns, QDir::Files))
                if (name != vault && name != device) files << dir.absoluteFilePath(name);
        }

        folders->clear();
        for (const QString& sub : { QStringLiteral("attachments/dm"), QStringLiteral("gifs") }) {
            const QString folder = dataDirPath + QLatin1Char('/') + sub + QLatin1Char('/') + accountId;
            if (QDir(folder).exists()) folders->append(folder);
        }
        return files;
    }
}

int LocalVault::eraseKeepingVault(const QString& accountId) {
    if (!isAccountId(accountId)) return 0;

    const QMutexLocker locked(&vaultFileLock());
    QStringList folders;
    int removed = 0;
    for (const QString& f : relinkableMaterial(dataDir(), accountId, &folders))
        if (QFile::remove(f)) ++removed;
    for (const QString& folder : folders) {
        QDir d(folder);
        if (insideDataDir(d) && d.removeRecursively()) ++removed;
    }
    return removed;
}

int LocalVault::quarantine(const QString& accountId) {
    if (!isAccountId(accountId)) return 0;

    const QMutexLocker locked(&vaultFileLock());

    // One folder per time it happens, next to the vault: nothing written over.
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddhhmmss"));
    const QString target = dataDir() + QStringLiteral("/quarantine/") + accountId + QLatin1Char('-') + stamp;
    if (!QDir().mkpath(target)) {
        qWarning() << "LocalVault: could not make the quarantine folder";
        return 0;
    }

    QStringList folders;
    int moved = 0;
    for (const QString& f : relinkableMaterial(dataDir(), accountId, &folders)) {
        if (QFile::rename(f, target + QLatin1Char('/') + QFileInfo(f).fileName())) ++moved;
        else qWarning() << "LocalVault: could not move into quarantine" << QFileInfo(f).fileName();
    }
    for (const QString& folder : folders) {
        if (!insideDataDir(QDir(folder))) continue;
        const QString name = QFileInfo(folder).dir().dirName() + QLatin1Char('-') + accountId;
        if (QDir().rename(folder, target + QLatin1Char('/') + name)) ++moved;
        else qWarning() << "LocalVault: could not move a folder into quarantine";
    }
    return moved;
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
    // A key a rotation replaced seals under the key that replaced it, and the
    // envelope says which.
    QByteArray sealing = sealingKey(key);
    QJsonObject envelope = sealRaw(sealing, plaintext);
    envelope["kid"] = keyId(sealing);
    wipe(sealing);
    return envelope;
}

QJsonObject LocalVault::sealRaw(const QByteArray& key, const QByteArray& plaintext) {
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
    // Under the key it names, when that is held and is not the one given.
    const QString kid = envelope.value("kid").toString();
    if (!kid.isEmpty() && kid != keyId(key)) {
        QByteArray held = heldKey(kid);
        if (!held.isEmpty()) {
            const auto wipeHeld = qScopeGuard([&held] { wipe(held); });
            return openRaw(held, envelope);
        }
    }

    // From before key ids: under the key given, or one a rotation replaced.
    if (kid.isEmpty()) {
        try {
            return openRaw(key, envelope);
        } catch (const std::exception&) {
            QList<QByteArray> keys = heldKeys();
            const auto wipeKeys = qScopeGuard([&keys] { wipe(keys); });
            for (const QByteArray& other : std::as_const(keys)) {
                if (other == key) continue;
                try {
                    return openRaw(other, envelope);
                } catch (const std::exception&) {
                }
            }
            throw;
        }
    }

    return openRaw(key, envelope);
}

QByteArray LocalVault::openRaw(const QByteArray& key, const QJsonObject& envelope) {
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

bool LocalVault::isDeviceId(const QString& deviceId) {
    // Made by a device for itself, and shown to nobody: one form only, so one
    // device never names two files.
    static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    return shape.match(deviceId).hasMatch();
}

QString LocalVault::deviceFile(const QString& prefix, const QString& accountId,
                               const QString& peerUserId, const QString& deviceId) {
    if (!isAccountId(accountId) || !isPeerId(peerUserId) || !isDeviceId(deviceId)) return QString();
    return dataDir() + QLatin1Char('/') + prefix + accountId + QLatin1Char('_') + peerUserId
         + QLatin1Char('_') + deviceId + QStringLiteral(".json");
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
    const QMutexLocker locked(&fileLock(path));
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

QRecursiveMutex& LocalVault::fileLock(const QString& path) {
    // A fixed set, so nothing grows with the files written; two files that
    // share one only wait for each other.
    static QRecursiveMutex locks[64];
    return locks[qHash(path) % 64];
}

QStringList LocalVault::sealedFilesFor(const QString& accountId) {
    QDir dir(dataDir());
    if (!dir.exists() || !isAccountId(accountId)) return {};

    // Every store is a file named "<what>_<account>.json", or with a peer
    // after the account; not the vault, whose wraps are not files' seals.
    QFileInfoList found = dir.entryInfoList({ QStringLiteral("*_%1.json").arg(accountId),
                                              QStringLiteral("*_%1_*.json").arg(accountId) }, QDir::Files);
    found.erase(std::remove_if(found.begin(), found.end(), [](const QFileInfo& f) {
        return f.fileName().startsWith(QLatin1String("dm_vault_"));
    }), found.end());

    // The GIF favourites are sealed under the key itself, in a folder of their own.
    const QDir gifs(accountFolder(QStringLiteral("gifs"), accountId));
    if (gifs.exists() && insideDataDir(gifs))
        found += gifs.entryInfoList({ QStringLiteral("*.json") }, QDir::Files);

    // The notes key, wrapped under each account's key that opens it.
    const QFileInfo notesKeys(dataDir() + QStringLiteral("/notes_keys.json"));
    if (notesKeys.exists()) found.append(notesKeys);

    // Oldest written first: what a store wrote lately it is likely to write
    // again soon, under the new key anyway.
    std::sort(found.begin(), found.end(), [](const QFileInfo& a, const QFileInfo& b) {
        return a.lastModified() < b.lastModified();
    });

    QStringList out;
    for (const QFileInfo& f : std::as_const(found)) out << f.absoluteFilePath();
    return out;
}

namespace {
    /** @brief Deepest a sealed file's JSON is walked for envelopes; the stores nest a level or two. */
    constexpr int kMaxResealDepth = 16;
}

std::optional<QJsonObject> LocalVault::openedCopy(const QString& path, const QByteArray& key) {
    QJsonObject file;
    {
        const QMutexLocker locked(&fileLock(path));
        QFile f(path);
        if (!f.exists() || !f.open(QIODevice::ReadOnly)) return std::nullopt;
        QJsonParseError error{};
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
        file = doc.object();
    }

    // Every envelope opened in place; one that does not open makes the whole
    // copy useless, so none is made.
    bool failed = false;
    std::function<void(QJsonValue&, int)> walk = [&](QJsonValue& value, int depth) {
        if (failed) return;
        if (depth > kMaxResealDepth) { failed = true; return; }

        if (value.isObject()) {
            QJsonObject obj = value.toObject();
            if (obj.value("nonce").isString() && obj.value("cipher").isString()) {
                QByteArray plain;
                try {
                    plain = open(key, obj);
                } catch (const std::exception&) {
                    failed = true;
                    return;
                }
                // What the store keeps beside the seal ("v" and the like) stays.
                obj.remove(QStringLiteral("nonce"));
                obj.remove(QStringLiteral("cipher"));
                obj.remove(QStringLiteral("kid"));
                obj["$plain"] = toB64(plain);
                wipe(plain);
                value = obj;
                return;
            }

            for (auto it = obj.begin(); it != obj.end(); ++it) {
                QJsonValue child = it.value();
                walk(child, depth + 1);
                it.value() = child;
            }
            value = obj;
            return;
        }

        if (value.isArray()) {
            QJsonArray arr = value.toArray();
            for (qsizetype i = 0; i < arr.size(); ++i) {
                QJsonValue child = arr.at(i);
                walk(child, depth + 1);
                arr.replace(i, child);
            }
            value = arr;
        }
    };

    QJsonValue root(file);
    walk(root, 0);
    if (failed) return std::nullopt;
    return root.toObject();
}

std::optional<QJsonObject> LocalVault::sealedCopy(const QJsonObject& opened, const QByteArray& key) {
    bool failed = false;
    std::function<void(QJsonValue&, int)> walk = [&](QJsonValue& value, int depth) {
        if (failed) return;
        if (depth > kMaxResealDepth) { failed = true; return; }

        if (value.isObject()) {
            QJsonObject obj = value.toObject();
            if (obj.contains("$plain")) {
                const QJsonValue b64 = obj.take(QStringLiteral("$plain"));
                if (!b64.isString() || obj.contains("nonce") || obj.contains("cipher")) { failed = true; return; }
                auto decoded = QByteArray::fromBase64Encoding(b64.toString().toLatin1(),
                                                              QByteArray::AbortOnBase64DecodingErrors);
                if (!decoded) { failed = true; return; }
                const QJsonObject sealed = seal(key, *decoded);
                wipe(*decoded);
                for (auto it = sealed.begin(); it != sealed.end(); ++it) obj.insert(it.key(), it.value());
                value = obj;
                return;
            }

            for (auto it = obj.begin(); it != obj.end(); ++it) {
                QJsonValue child = it.value();
                walk(child, depth + 1);
                it.value() = child;
            }
            value = obj;
            return;
        }

        if (value.isArray()) {
            QJsonArray arr = value.toArray();
            for (qsizetype i = 0; i < arr.size(); ++i) {
                QJsonValue child = arr.at(i);
                walk(child, depth + 1);
                arr.replace(i, child);
            }
            value = arr;
        }
    };

    QJsonValue root(opened);
    walk(root, 0);
    if (failed) return std::nullopt;
    return root.toObject();
}

LocalVault::Resealed LocalVault::resealFile(const QString& path, const QByteArray& currentKey,
                                            const QList<QByteArray>& oldKeys)
{
    Resealed result;
    const QString current = keyId(currentKey);
    if (current.isEmpty() || oldKeys.isEmpty()) return result;

    QHash<QString, int> oldById;
    for (int i = 0; i < oldKeys.size(); ++i) oldById.insert(keyId(oldKeys.at(i)), i);

    // Read, sealed and written under the lock every write takes: a store
    // writing meanwhile writes before or after, never in between.
    const QMutexLocker locked(&fileLock(path));
    const QJsonObject file = readJson(path);
    if (file.isEmpty()) return result;

    // Sealed again under the current key: an envelope it names, or one from
    // before key ids that an old key opens. One under another key (a
    // notebook's, another account's) is not this rotation's, and stays.
    auto resealEnvelope = [&](const QJsonObject& envelope, QJsonObject& out) -> bool {
        const QString kid = envelope.value("kid").toString();
        if (kid == current) return false;

        QList<int> tries;
        if (kid.isEmpty()) {
            for (int i = 0; i < oldKeys.size(); ++i) tries << i;
        } else if (oldById.contains(kid)) {
            tries << oldById.value(kid);
        } else {
            return false;
        }

        for (int i : std::as_const(tries)) {
            QByteArray plain;
            try {
                plain = openRaw(oldKeys.at(i), envelope);
            } catch (const std::exception&) {
                continue;
            }

            const QJsonObject sealed = sealRaw(currentKey, plain);
            wipe(plain);
            out = envelope;
            out["nonce"]  = sealed["nonce"];
            out["cipher"] = sealed["cipher"];
            out["kid"]    = current;
            ++result.resealed;
            return true;
        }

        // It names an old key, and that key does not open it: damaged, and as
        // unreadable after the rotation as before.
        if (!kid.isEmpty()) ++result.unreadable;
        return false;
    };

    std::function<bool(QJsonValue&, int)> walk = [&](QJsonValue& value, int depth) -> bool {
        if (depth > kMaxResealDepth) return false;

        if (value.isObject()) {
            QJsonObject obj = value.toObject();
            if (obj.value("nonce").isString() && obj.value("cipher").isString()) {
                QJsonObject out;
                if (!resealEnvelope(obj, out)) return false;
                value = out;
                return true;
            }

            bool changed = false;
            for (auto it = obj.begin(); it != obj.end(); ++it) {
                QJsonValue child = it.value();
                if (walk(child, depth + 1)) {
                    it.value() = child;
                    changed = true;
                }
            }
            if (changed) value = obj;
            return changed;
        }

        if (value.isArray()) {
            QJsonArray arr = value.toArray();
            bool changed = false;
            for (qsizetype i = 0; i < arr.size(); ++i) {
                QJsonValue child = arr.at(i);
                if (walk(child, depth + 1)) {
                    arr.replace(i, child);
                    changed = true;
                }
            }
            if (changed) value = arr;
            return changed;
        }

        return false;
    };

    QJsonValue root(file);
    if (walk(root, 0)) writeJsonAtomically(path, root.toObject());
    return result;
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

        // Linked devices (17d): this device's id and name, the account's
        // sync and code keys, and each conversation's history agreement.
        QStringLiteral("dm_device_%1.json").arg(accountId),
        QStringLiteral("dm_device_names_%1.json").arg(accountId),
        QStringLiteral("dm_account_keys_%1.json").arg(accountId),
        QStringLiteral("dm_conv_%1_*.json").arg(accountId),

        // The sync log (17d-2): how far this device has read and written, and
        // the entries it can hand a sibling. Never in a link transfer: a new
        // device starts reading from the start.
        QStringLiteral("sync_state_%1.json").arg(accountId),
        QStringLiteral("sync_cache_%1.json").arg(accountId),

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
    QJsonObject wrap = sealRaw(wrappingKey, masterKey);
    sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));

    // The setting goes with the wrap, so a later version can raise it and
    // still open what this one made; and which key it holds, so a rotation
    // knows which wraps it leaves behind.
    wrap["type"]  = QLatin1String(type);
    wrap["holds"] = keyId(masterKey);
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
            masterKey = openRaw(wrappingKey, wrap);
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
    // The same key, wrapped again: the backup-code and device wraps hold it
    // too, and stay.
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
