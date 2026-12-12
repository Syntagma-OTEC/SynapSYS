#include "LocalVault.h"
#include "AccountFiles.h"
#include "KeyRing.h"
#include "SealedFiles.h"
#include "src/crypto/SecretWipe.h"

#include <sodium.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QDateTime>
#include <QDebug>
#include <QMutex>
#include <QMutexLocker>
#include <stdexcept>

namespace synapsys::network {

namespace {
    constexpr int   kVaultVersion = 2;
    constexpr auto  kWrapPassword = "password";
    constexpr auto  kWrapBackup   = "backup";
    constexpr auto  kWrapDevice   = "device";

    // Versioned, so a future change to the derivation is distinguishable rather
    // than silently producing wraps that no longer open.
    constexpr auto  kDeviceDomain = "synapsys-dm-vault-device-v1";

    // Never more than this read back from a vault, whatever it holds.
    constexpr int   kMaxStoredOldKeys = 64;

    // Password changes made while none was answered, each with its own key.
    constexpr int   kMaxPending = 4;

    // A password is the one secret here a person chose, so its wrap costs the
    // most to guess. A device key is random already and keeps the lighter setting.
    constexpr unsigned long long kPasswordOps = crypto_pwhash_OPSLIMIT_MODERATE;
    constexpr size_t             kPasswordMem = crypto_pwhash_MEMLIMIT_MODERATE;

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

    /** @brief Every name an account's store files have: "<what>_<account>.json" or with a peer after it, and set-aside copies. */
    QStringList accountPatterns(const QString& accountId) {
        return { QStringLiteral("*_%1.json").arg(accountId), QStringLiteral("*_%1.json.*").arg(accountId),
                 QStringLiteral("*_%1_*.json").arg(accountId), QStringLiteral("*_%1_*.json.*").arg(accountId) };
    }

    /** @return @p vault, known to be no newer than this client; a later one throws, before anything is written or set aside. */
    QJsonObject known(QJsonObject vault) {
        if (vault.value("version").toInt(kVaultVersion) > kVaultVersion) throw SealedFiles::NewerFormat();
        return vault;
    }

    /** @return The vault at @p path to change; none there (@p missing), a newer one or one read without wraps throws first. */
    QJsonObject vaultAt(const QString& path, const char* missing) {
        if (path.isEmpty() || !QFile::exists(path)) throw std::runtime_error(missing);
        QJsonObject vault = known(SealedFiles::readJson(path));
        if (!vault.value("wraps").isArray()) throw std::runtime_error("The vault could not be read");
        return vault;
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
    if (!AccountFiles::isAccountId(accountId)) throw std::invalid_argument("LocalVault: account id is not shaped like one");

    const QMutexLocker locked(&vaultFileLock());
    Unlocked result;
    const QString path = vaultPathFor(accountId);

    if (QFile::exists(path)) {
        QJsonObject vault = vaultAt(path, "No vault");
        bool outdated = false;
        int opened = -1;
        result.masterKey = openWrapOfType(vault, kWrapPassword, storageSecret, &opened, &outdated);
        if (result.masterKey.size() == crypto_secretbox_KEYBYTES) {
            const QString kid = KeyRing::keyId(result.masterKey);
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
                    SealedFiles::writeJsonAtomically(path, vault);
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
    SealedFiles::writeJsonAtomically(path, vault);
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
    QJsonObject vault;
    try {
        vault = vaultAt(path, "No vault to rotate");
    } catch (...) {
        synapsys::crypto::wipeOwned(out.newKey);
        throw;
    }

    // The session's key must be the vault's: one a rotation already replaced
    // would leave what was written since under a key nothing keeps.
    QList<QByteArray> oldKeys{ QByteArray(currentKey.constData(), currentKey.size()) };
    const QJsonObject rotation = vault.value("rotation").toObject();
    if (!rotation.isEmpty()) {
        if (rotation["to"].toString() != KeyRing::keyId(currentKey)) {
            synapsys::crypto::wipeOwned(oldKeys);
            synapsys::crypto::wipeOwned(out.newKey);
            throw std::runtime_error("The session's key is not the vault's current key");
        }
        oldKeys += openOldKeys(rotation, currentKey);
    }
    if (oldKeys.size() > KeyRing::kMaxOldKeys) {
        synapsys::crypto::wipeOwned(oldKeys);
        synapsys::crypto::wipeOwned(out.newKey);
        throw std::runtime_error("Too many rotations still being sealed again");
    }

    // A password change never answered may have reached the server all the
    // same, and only a sign-in with a password tells: its wrap stays. One
    // settled now would drop it, so none is made until then.
    QJsonArray pending = vault.value("pending").toArray();
    if ((settled && !pending.isEmpty()) || pending.size() >= kMaxPending) {
        synapsys::crypto::wipeOwned(oldKeys);
        synapsys::crypto::wipeOwned(out.newKey);
        throw std::runtime_error("A password change is still waiting for its answer");
    }

    QJsonArray wraps = vault["wraps"].toArray();
    wraps.push_back(wrap);
    vault["version"] = kVaultVersion;
    vault["wraps"]   = wraps;

    const QJsonObject entry = makeRotationEntry(out.newKey, oldKeys);
    synapsys::crypto::wipeOwned(oldKeys);

    if (settled) {
        vault["rotation"] = entry;
        dropWrapsNotHolding(vault, KeyRing::keyId(out.newKey),
                            { QLatin1String(kWrapPassword), QLatin1String(kWrapBackup), QLatin1String(kWrapDevice) });
    } else {
        pending.push_back(entry);
        vault["pending"] = pending;
    }

    try {
        SealedFiles::writeJsonAtomically(path, vault);
    } catch (...) {
        synapsys::crypto::wipeOwned(out.newKey);
        throw;
    }
    return out;
}

bool LocalVault::settleRotation(const QString& accountId, const QString& wrapId, bool keep) {
    if (wrapId.isEmpty()) return false;

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return false;

    QJsonObject vault = SealedFiles::readJson(path);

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

    SealedFiles::writeJsonAtomically(path, vault);
    return true;
}

QList<QByteArray> LocalVault::oldKeysFor(const QString& accountId, const QByteArray& currentKey) {
    if (!AccountFiles::isAccountId(accountId) || currentKey.size() != crypto_secretbox_KEYBYTES) return {};

    QJsonObject vault;
    {
        const QMutexLocker locked(&vaultFileLock());
        vault = SealedFiles::readJson(vaultPathFor(accountId));
    }
    return openOldKeys(vault.value("rotation").toObject(), currentKey);
}

bool LocalVault::finishRotation(const QString& accountId, const QByteArray& currentKey) {
    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return true;

    QJsonObject vault = SealedFiles::readJson(path);
    const QJsonObject rotation = vault.value("rotation").toObject();
    if (rotation.isEmpty()) return true;
    if (rotation["to"].toString() != KeyRing::keyId(currentKey)) return false;

    // The old keys were only ever in this entry, sealed under the new one.
    vault.remove("rotation");
    SealedFiles::writeJsonAtomically(path, vault);
    return true;
}

bool LocalVault::rotationInProgress(const QString& accountId) {
    if (!AccountFiles::isAccountId(accountId)) return false;

    const QMutexLocker locked(&vaultFileLock());
    const QJsonObject vault = SealedFiles::readJson(vaultPathFor(accountId));
    return vault.value("rotation").isObject() || !vault.value("pending").toArray().isEmpty();
}

QJsonObject LocalVault::makeRotationEntry(const QByteArray& newKey, const QList<QByteArray>& oldKeys) {
    QJsonArray old;
    for (const QByteArray& key : oldKeys) {
        QJsonObject sealed = SealedFiles::sealRaw(newKey, key);
        sealed["kid"] = KeyRing::keyId(key);
        old.push_back(sealed);
    }

    QJsonObject entry;
    entry["to"]  = KeyRing::keyId(newKey);
    entry["old"] = old;
    return entry;
}

QList<QByteArray> LocalVault::openOldKeys(const QJsonObject& entry, const QByteArray& key) {
    if (entry.isEmpty() || key.size() != crypto_secretbox_KEYBYTES || entry["to"].toString() != KeyRing::keyId(key)) return {};

    QList<QByteArray> out;
    for (const QJsonValue& v : entry["old"].toArray()) {
        if (out.size() >= kMaxStoredOldKeys) break;

        QByteArray old;
        try {
            old = SealedFiles::openRaw(key, v.toObject());
        } catch (const std::exception&) {
            // Damaged: what is sealed under it stays unread, as it would anyway.
            qWarning() << "LocalVault: an old key in the vault could not be opened.";
        }
        if (old.size() == crypto_secretbox_KEYBYTES) out.append(old);
        else synapsys::crypto::wipeOwned(old);
    }
    return out;
}

void LocalVault::dropWrapsNotHolding(QJsonObject& vault, const QString& kid, const QStringList& types) {
    // A wrap from before key ids holds the key from before the first rotation, never a new one.
    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        const QJsonObject w = v.toObject();
        if (types.contains(w["type"].toString()) && w["holds"].toString() != kid) continue;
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

bool LocalVault::hasPendingChange(const QString& accountId) {
    if (!AccountFiles::isAccountId(accountId)) return false;

    const QMutexLocker locked(&vaultFileLock());
    return !SealedFiles::readJson(vaultPathFor(accountId)).value("pending").toArray().isEmpty();
}

QString LocalVault::addPasswordWrap(const QString& accountId, const QByteArray& masterKey, const QString& newSecret) {
    if (masterKey.size() != crypto_secretbox_KEYBYTES || newSecret.isEmpty())
        throw std::invalid_argument("LocalVault: no master key or no secret to wrap under");

    // The slow part first, outside the lock.
    const QJsonObject wrap = makeWrap(masterKey, newSecret, kWrapPassword, kPasswordOps, kPasswordMem);

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    QJsonObject vault = vaultAt(path, "No vault to add a password wrap to");
    if (!isCurrentKey(vault, KeyRing::keyId(masterKey)))
        throw std::runtime_error("Not the vault's current key");

    QJsonArray wraps = vault["wraps"].toArray();
    wraps.push_back(wrap);
    vault["version"] = kVaultVersion;
    vault["wraps"]   = wraps;
    SealedFiles::writeJsonAtomically(path, vault);
    return wrap["salt"].toString();
}

void LocalVault::settlePasswordWrap(const QString& accountId, const QString& wrapId, bool keep) {
    if (wrapId.isEmpty()) return;

    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return;

    QJsonObject vault = SealedFiles::readJson(path);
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
    SealedFiles::writeJsonAtomically(path, vault);
}

// --- Key ids and the keys in memory ---

QByteArray LocalVault::openWithPassword(const QString& accountId, const QString& storageSecret) {
    if (!AccountFiles::isAccountId(accountId) || storageSecret.isEmpty()) return {};

    QJsonObject vault;
    {
        const QMutexLocker locked(&vaultFileLock());
        const QString path = vaultPathFor(accountId);
        if (!QFile::exists(path)) return {};
        vault = known(SealedFiles::readJson(path));
    }

    // Read and left as it is: a wrong password here is only a wrong password.
    QByteArray masterKey = openWrapOfType(vault, kWrapPassword, storageSecret, nullptr, nullptr);
    if (masterKey.size() == crypto_secretbox_KEYBYTES) return masterKey;

    if (!masterKey.isEmpty()) sodium_memzero(masterKey.data(), static_cast<size_t>(masterKey.size()));
    return {};
}

// --- The device wrap ---

QByteArray LocalVault::unlockWithDeviceKey(const QString& accountId, const QByteArray& deviceKey) {
    if (!AccountFiles::isAccountId(accountId) || deviceKey.size() != kDeviceKeyBytes) return {};

    const QString path = vaultPathFor(accountId);
    if (!QFile::exists(path)) return {};

    // Never sets anything aside, nor starts a vault: without the password
    // there would be no password wrap, and the next login would lose it all.
    QByteArray wrappingKey = deviceWrappingKey(deviceKey);
    QByteArray masterKey;
    for (const QJsonValue& v : known(SealedFiles::readJson(path))["wraps"].toArray()) {
        const QJsonObject wrap = v.toObject();
        if (wrap["type"].toString() != QLatin1String(kWrapDevice)) continue;

        try {
            masterKey = SealedFiles::openRaw(wrappingKey, wrap);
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
    QJsonObject vault = vaultAt(path, "No vault to add a device wrap to");

    // One remembered login at a time, so one device wrap.
    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() != QLatin1String(kWrapDevice))
            kept.push_back(v);
    }

    // Always the vault's current key: one a rotation replaced opens nothing
    // written since.
    QByteArray key = KeyRing::sealingKey(masterKey);
    if (!isCurrentKey(vault, KeyRing::keyId(key))) {
        synapsys::crypto::wipeOwned(key);
        throw std::runtime_error("Not the vault's current key");
    }

    QByteArray wrappingKey = deviceWrappingKey(deviceKey);
    QJsonObject wrap = SealedFiles::sealRaw(wrappingKey, key);
    sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));
    wrap["type"]  = QLatin1String(kWrapDevice);
    wrap["holds"] = KeyRing::keyId(key);
    synapsys::crypto::wipeOwned(key);
    kept.push_back(wrap);

    vault["version"] = kVaultVersion;
    vault["wraps"]   = kept;
    SealedFiles::writeJsonAtomically(path, vault);
}

void LocalVault::removeDeviceWrap(const QString& accountId) {
    const QMutexLocker locked(&vaultFileLock());
    const QString path = vaultPathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return;

    QJsonObject vault = SealedFiles::readJson(path);
    QJsonArray kept;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() != QLatin1String(kWrapDevice))
            kept.push_back(v);
    }

    // Nothing to write for a vault that had none.
    if (kept.size() == vault["wraps"].toArray().size()) return;

    vault["wraps"] = kept;
    SealedFiles::writeJsonAtomically(path, vault);
}

bool LocalVault::hasDeviceWrap(const QString& accountId) {
    for (const QJsonValue& v : SealedFiles::readJson(vaultPathFor(accountId))["wraps"].toArray()) {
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

int LocalVault::dropBackupCodeWraps(const QString& accountId) {
    if (!AccountFiles::isAccountId(accountId)) return 0;

    const QMutexLocker locked(&vaultFileLock());
    return dropBackupCodeWrapsLocked(vaultPathFor(accountId));
}

int LocalVault::dropBackupCodeWrapsLocked(const QString& path) {
    if (!QFile::exists(path)) return 0;

    // The codes open the account's code key on the server now, never this device's master key.
    QJsonObject vault = SealedFiles::readJson(path);
    QJsonArray kept;
    int dropped = 0;
    for (const QJsonValue& v : vault["wraps"].toArray()) {
        if (v.toObject()["type"].toString() == QLatin1String(kWrapBackup)) {
            ++dropped;
            continue;
        }
        kept.push_back(v);
    }
    if (dropped == 0 && !vault.contains("codesStale")) return 0;

    vault["wraps"] = kept;
    vault.remove("codesStale");
    SealedFiles::writeJsonAtomically(path, vault);
    return dropped;
}

int LocalVault::purge(const QString& accountId) {
    // The id comes from the server. One that is not shaped like an id
    // names nothing here, and nothing is removed for it.
    if (!AccountFiles::isAccountId(accountId)) return 0;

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
        QDir dir(AccountFiles::accountFolder(sub, accountId));
        if (AccountFiles::insideDataDir(dir) && dir.exists() && dir.removeRecursively()) ++removed;

        QDir parent(AccountFiles::dataDir() + QLatin1Char('/') + sub);
        if (!parent.exists()) continue;
        const QStringList asideFolders = parent.entryList({ accountId + QStringLiteral(".unreadable-*") },
                                                          QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& name : asideFolders) {
            QDir aside(parent.absoluteFilePath(name));
            if (AccountFiles::insideDataDir(aside) && aside.removeRecursively()) ++removed;
        }
    }

    return removed;
}

int LocalVault::eraseAccount(const QString& accountId) {
    if (!AccountFiles::isAccountId(accountId)) return 0;

    const QMutexLocker locked(&vaultFileLock());
    return eraseLocked(accountId);
}

int LocalVault::eraseLocked(const QString& accountId) {
    int removed = purgeLocked(accountId);

    QDir dir(AccountFiles::dataDir());
    if (!dir.exists()) return removed;
    for (const QString& name : dir.entryList(accountPatterns(accountId), QDir::Files))
        if (QFile::remove(dir.absoluteFilePath(name))) ++removed;
    return removed;
}

namespace {
    /** @brief The account's files and folders a removed device gives up: all but the vault and the device file. */
    QStringList relinkableMaterial(const QString& dataDirPath, const QString& accountId, QStringList* folders) {
        QDir dir(dataDirPath);
        QStringList files;
        if (dir.exists()) {
            const QString vault = QStringLiteral("dm_vault_%1.json").arg(accountId);
            const QString device = QStringLiteral("dm_device_%1.json").arg(accountId);
            for (const QString& name : dir.entryList(accountPatterns(accountId), QDir::Files))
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
    if (!AccountFiles::isAccountId(accountId)) return 0;

    const QMutexLocker locked(&vaultFileLock());
    QStringList folders;
    int removed = 0;
    for (const QString& f : relinkableMaterial(AccountFiles::dataDir(), accountId, &folders))
        if (QFile::remove(f)) ++removed;
    for (const QString& folder : folders) {
        QDir d(folder);
        if (AccountFiles::insideDataDir(d) && d.removeRecursively()) ++removed;
    }
    return removed;
}

int LocalVault::quarantine(const QString& accountId) {
    if (!AccountFiles::isAccountId(accountId)) return 0;

    const QMutexLocker locked(&vaultFileLock());

    // One folder per time it happens, next to the vault: nothing written over.
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddhhmmss"));
    const QString target = AccountFiles::dataDir() + QStringLiteral("/quarantine/") + accountId + QLatin1Char('-') + stamp;
    if (!QDir().mkpath(target)) {
        qWarning() << "LocalVault: could not make the quarantine folder";
        return 0;
    }

    QStringList folders;
    int moved = 0;
    for (const QString& f : relinkableMaterial(AccountFiles::dataDir(), accountId, &folders)) {
        if (QFile::rename(f, target + QLatin1Char('/') + QFileInfo(f).fileName())) ++moved;
        else qWarning() << "LocalVault: could not move into quarantine" << QFileInfo(f).fileName();
    }
    for (const QString& folder : folders) {
        if (!AccountFiles::insideDataDir(QDir(folder))) continue;
        const QString name = QFileInfo(folder).dir().dirName() + QLatin1Char('-') + accountId;
        if (QDir().rename(folder, target + QLatin1Char('/') + name)) ++moved;
        else qWarning() << "LocalVault: could not move a folder into quarantine";
    }
    return moved;
}

bool LocalVault::holdsAnythingFor(const QString& accountId) {
    if (!AccountFiles::isAccountId(accountId)) return false;

    const QMutexLocker locked(&vaultFileLock());
    if (QFile::exists(vaultPathFor(accountId))) return true;
    for (const QString& f : storeFilesFor(accountId))
        if (QFile::exists(f)) return true;

    const QDir dir(AccountFiles::dataDir());
    return dir.exists() && !dir.entryList(accountPatterns(accountId), QDir::Files).isEmpty();
}

int LocalVault::setAside(const QString& accountId) {
    // Renamed, not removed: everything the account had, under a suffix that
    // says when it was set aside, where somebody with the right password can
    // still find it.
    const QString suffix = QStringLiteral(".unreadable-")
                         + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddhhmmss"));

    if (!AccountFiles::isAccountId(accountId)) return 0;

    // The vault kept aside keeps no wraps of its master key by a backup code: a code no longer
    // opens anything on this device, and must not open what was set aside either. Called with the
    // vault files' lock held (unlock()).
    dropBackupCodeWrapsLocked(vaultPathFor(accountId));

    int moved = 0;
    QStringList files = storeFilesFor(accountId);
    files << vaultPathFor(accountId);
    for (const QString& f : files) {
        if (!QFile::exists(f)) continue;
        if (QFile::rename(f, f + suffix)) ++moved;
        else qWarning() << "LocalVault: could not set aside" << f;
    }

    for (const QString& sub : { QStringLiteral("attachments/dm"), QStringLiteral("gifs") }) {
        const QString dir = AccountFiles::accountFolder(sub, accountId);
        if (!AccountFiles::insideDataDir(QDir(dir)) || !QDir(dir).exists()) continue;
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
    if (!AccountFiles::isAccountId(accountId) || !exists(accountId)) return {};

    static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    const QString tag = SealedFiles::readJson(vaultPathFor(accountId)).value("server").toString();
    return shape.match(tag).hasMatch() ? tag : QString();
}

// --- The shared envelope ---

// --- Files ---

QString LocalVault::vaultPathFor(const QString& accountId) {
    return AccountFiles::accountFile(QStringLiteral("dm_vault_"), accountId);
}

QStringList LocalVault::storeFilesFor(const QString& accountId, bool setAsideCopies) {
    QDir dir(AccountFiles::dataDir());
    // The id goes into name filters below; only one with no wildcard in it.
    if (!dir.exists() || !AccountFiles::isAccountId(accountId)) return {};

    // dm_session_ and dm_history_ carry a peer id after the account id, so
    // these have to be prefix matches rather than exact names.
    QStringList patterns = {
        QStringLiteral("dm_identity_%1.json").arg(accountId),
        QStringLiteral("dm_prekeys_%1.json").arg(accountId),
        QStringLiteral("dm_peers_%1.json").arg(accountId),
        QStringLiteral("dm_unread_%1.json").arg(accountId),
        QStringLiteral("dm_session_%1_*.json").arg(accountId),
        QStringLiteral("dm_history_%1_*.json").arg(accountId),

        // Linked devices: this device's id and name, the account's
        // sync and code keys, and each conversation's history agreement.
        QStringLiteral("dm_device_%1.json").arg(accountId),
        QStringLiteral("dm_device_names_%1.json").arg(accountId),
        QStringLiteral("dm_account_keys_%1.json").arg(accountId),
        QStringLiteral("dm_conv_%1_*.json").arg(accountId),
        QStringLiteral("dm_first_%1_*.json").arg(accountId),   // requests waiting for a first message

        // The sync log: how far this device has read and written, and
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

        // First contact: banners dismissed, the verified-only setting, requests held.
        QStringLiteral("first_contact_%1.json").arg(accountId),
        QStringLiteral("blocked_local_%1.json").arg(accountId),

        // The key log: the latest head verified, contradictions found, heads told.
        QStringLiteral("key_log_%1.json").arg(accountId),

        // Plexus: the linked servers' keys and aliases, and the names of people on them.
        QStringLiteral("plexus_peers_%1.json").arg(accountId),

        // Where each send to a linked server's person stands, for conversations that keep history.
        QStringLiteral("dm_sends_%1.json").arg(accountId),

        // Plexus Hubs: the last post read per hub channel and the acts waiting to send.
        QStringLiteral("hub_%1.json").arg(accountId),

        // Friends: the friends record, as the sync log carries it.
        QStringLiteral("friends_%1.json").arg(accountId),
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
    QJsonObject wrap = SealedFiles::sealRaw(wrappingKey, masterKey);
    sodium_memzero(wrappingKey.data(), static_cast<size_t>(wrappingKey.size()));

    // The setting goes with the wrap, so a later version can raise it and
    // still open what this one made; and which key it holds, so a rotation
    // knows which wraps it leaves behind.
    wrap["type"]  = QLatin1String(type);
    wrap["holds"] = KeyRing::keyId(masterKey);
    wrap["salt"] = QString::fromLatin1(salt.toBase64());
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

        const QByteArray salt = QByteArray::fromBase64(wrap["salt"].toString().toLatin1());
        if (salt.size() != crypto_pwhash_SALTBYTES) continue;

        unsigned long long opsLimit = 0;
        size_t memLimit = 0;
        if (!wrapCost(wrap, opsLimit, memLimit)) continue;

        QByteArray wrappingKey = deriveWrappingKey(secret, salt, opsLimit, memLimit);
        QByteArray masterKey;
        try {
            masterKey = SealedFiles::openRaw(wrappingKey, wrap);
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
