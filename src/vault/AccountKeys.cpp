#include "AccountKeys.h"
#include "src/crypto/SecretWipe.h"

#include "LocalVault.h"

#include <sodium.h>

#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

#include <QScopeGuard>

#include <algorithm>
#include <exception>

namespace synapsys::network {

namespace {

    /** @brief Base64 of exactly @p size bytes, or nothing. */
    std::optional<QByteArray> strictKey(const QJsonValue& value, int size) {
        if (!value.isString()) return std::nullopt;
        auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || decoded.decoded.size() != size) {
            if (decoded) synapsys::crypto::wipeOwned(*decoded);
            return std::nullopt;
        }
        return *decoded;
    }

    bool sameKey(const QByteArray& a, const QByteArray& b) {
        return a.size() == b.size() && sodium_memcmp(a.constData(), b.constData(), static_cast<size_t>(a.size())) == 0;
    }

    /** @brief A strict version: an integer in 1..2^32-1. */
    std::optional<quint32> strictVersion(const QJsonValue& version) {
        if (!version.isDouble()) return std::nullopt;
        const double v = version.toDouble();
        if (v < 1 || v > 4294967295.0 || v != static_cast<double>(static_cast<qint64>(v))) return std::nullopt;
        return static_cast<quint32>(v);
    }
}

/**
 * @brief Adds an older SK to the ring of @p keys: not the current one, not twice, newest first.
 * @return Whether it was added.
 */
static bool addToRing(AccountKeys::Keys& keys, const QByteArray& sk, quint32 version) {
    if (sk.size() != AccountKeys::kKeyBytes || version < 1 || sameKey(sk, keys.sk)) return false;
    for (const AccountKeys::OldSk& old : keys.ring)
        if (sameKey(sk, old.sk)) return false;

    // Before the first older one; at the cap the oldest goes.
    int at = 0;
    while (at < keys.ring.size() && keys.ring.at(at).version >= version) ++at;
    keys.ring.insert(at, AccountKeys::OldSk{ sk, version });
    while (keys.ring.size() > AccountKeys::kMaxRing) {
        synapsys::crypto::wipeOwned(keys.ring.last().sk);
        keys.ring.removeLast();
    }
    return true;
}

/** @brief Adds every SK of @p from's ring to @p keys's. @return Whether any was added. */
static bool mergeRing(AccountKeys::Keys& keys, const AccountKeys::Keys& from) {
    bool added = false;
    for (const AccountKeys::OldSk& old : from.ring) added = addToRing(keys, old.sk, old.version) || added;
    return added;
}

bool AccountKeys::Keys::isValid() const {
    return sk.size() == kKeyBytes && ck.size() == kKeyBytes && version >= 1;
}

QByteArray AccountKeys::Keys::skFor(quint32 skv) const {
    if (skv == version && isValid()) return sk;
    for (const OldSk& old : ring)
        if (old.version == skv) return old.sk;
    return {};
}

QList<QByteArray> AccountKeys::Keys::sksFor(quint32 skv) const {
    QList<QByteArray> out;
    if (skv == version && isValid()) out.append(sk);
    for (const OldSk& old : ring)
        if (old.version == skv) out.append(old.sk);
    return out;
}

void AccountKeys::Keys::wipe() {
    synapsys::crypto::wipeOwned(sk);
    synapsys::crypto::wipeOwned(ck);
    for (OldSk& old : ring) synapsys::crypto::wipeOwned(old.sk);
    ring.clear();
}

bool AccountKeys::exists(const QString& accountId) {
    const QString path = pathFor(accountId);
    return !path.isEmpty() && QFile::exists(path);
}

AccountKeys::Keys AccountKeys::fresh(quint32 version) {
    Keys keys;
    keys.sk = QByteArray(kKeyBytes, 0);
    keys.ck = QByteArray(kKeyBytes, 0);
    randombytes_buf(keys.sk.data(), kKeyBytes);
    randombytes_buf(keys.ck.data(), kKeyBytes);
    keys.version = version;
    return keys;
}

AccountKeys::Keys AccountKeys::create(const QString& accountId, const QByteArray& masterKey) {
    if (pathFor(accountId).isEmpty()) return {};

    // Made once: a second device gets the first one's pair, never a new one.
    if (exists(accountId)) return load(accountId, masterKey);

    Keys keys = fresh(1);
    if (!store(accountId, masterKey, keys)) {
        keys.wipe();
        return {};
    }
    return keys;
}

AccountKeys::Keys AccountKeys::load(const QString& accountId, const QByteArray& masterKey) {
    const QString path = pathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return {};

    QByteArray plain;
    try {
        plain = LocalVault::open(masterKey, LocalVault::readJson(path));
    } catch (const std::exception& e) {
        qWarning() << "Account keys could not be opened:" << e.what();
        return {};
    }
    const QJsonObject obj = QJsonDocument::fromJson(plain).object();
    synapsys::crypto::wipeOwned(plain);

    std::optional<Keys> keys = fromJson(obj);
    if (!keys) return Keys{};

    // Who has not acknowledged it yet: device ids only.
    for (const QJsonValue& v : obj.value("unacked").toArray())
        if (model::ids::isDeviceId(v.toString()) && !keys->unacked.contains(v.toString())) keys->unacked << v.toString();
    return *keys;
}

AccountKeys::Keys AccountKeys::replace(const QString& accountId, const QByteArray& masterKey, quint32 listVersion,
                                       const QStringList& unacked) {
    Keys old = load(accountId, masterKey);
    if (!old.isValid()) return {};

    // The list's version; never one a pair had already. The old SK joins the ring.
    Keys next = fresh(std::max(listVersion, old.version + 1));
    next.unacked = unacked;
    next.ring = old.ring;
    addToRing(next, old.sk, old.version);
    old.wipe();

    if (!store(accountId, masterKey, next)) {
        next.wipe();
        return {};
    }
    return next;
}

AccountKeys::Keys AccountKeys::successor(const Keys& held, quint32 listVersion) {
    if (!held.isValid()) return {};

    // As replace() makes it: the list's version, never one a pair had already; the old SK in the ring.
    Keys next = fresh(std::max(listVersion, held.version + 1));
    for (const OldSk& old : held.ring) next.ring.append(OldSk{ QByteArray(old.sk.constData(), old.sk.size()), old.version });
    addToRing(next, QByteArray(held.sk.constData(), held.sk.size()), held.version);
    return next;
}

bool AccountKeys::install(const QString& accountId, const QByteArray& masterKey, const Keys& keys) {
    if (!keys.isValid() || pathFor(accountId).isEmpty()) return false;

    // Whatever the held file has that the made pair lacks (an SK that came meanwhile) joins its ring.
    Keys next = keys;
    const auto wipeNext = qScopeGuard([&next] { next.wipe(); });
    next.ring.detach();
    for (OldSk& old : next.ring) old.sk = QByteArray(old.sk.constData(), old.sk.size());
    next.sk = QByteArray(keys.sk.constData(), keys.sk.size());
    next.ck = QByteArray(keys.ck.constData(), keys.ck.size());

    Keys held = load(accountId, masterKey);
    const auto wipeHeld = qScopeGuard([&held] { held.wipe(); });
    if (held.isValid()) {
        if (keys.version <= held.version) return false;
        mergeRing(next, held);
        addToRing(next, held.sk, held.version);
    }
    return store(accountId, masterKey, next);
}

bool AccountKeys::acknowledge(const QString& accountId, const QByteArray& masterKey, const QString& deviceId,
                              quint32 version) {
    Keys held = load(accountId, masterKey);
    const auto wipeHeld = qScopeGuard([&held] { held.wipe(); });
    if (!held.isValid() || held.version != version || !held.unacked.contains(deviceId)) return false;

    held.unacked.removeAll(deviceId);
    return store(accountId, masterKey, held);
}

bool AccountKeys::setUnacked(const QString& accountId, const QByteArray& masterKey, const QStringList& unacked) {
    Keys held = load(accountId, masterKey);
    const auto wipeHeld = qScopeGuard([&held] { held.wipe(); });
    if (!held.isValid()) return false;

    held.unacked = unacked;
    return store(accountId, masterKey, held);
}

bool AccountKeys::preferred(const Keys& a, const Keys& b) {
    const auto digest = [](const Keys& k) {
        QByteArray out(32, 0);
        crypto_generichash_state state;
        crypto_generichash_init(&state, nullptr, 0, static_cast<size_t>(out.size()));
        crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(k.sk.constData()),
                                  static_cast<unsigned long long>(k.sk.size()));
        crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(k.ck.constData()),
                                  static_cast<unsigned long long>(k.ck.size()));
        crypto_generichash_final(&state, reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()));
        return out;
    };
    return digest(a) < digest(b);
}

bool AccountKeys::import(const QString& accountId, const QByteArray& masterKey, const Keys& keys, bool* ringGrew) {
    if (ringGrew) *ringGrew = false;
    if (!keys.isValid() || pathFor(accountId).isEmpty()) return false;

    // Taken from another device: this one owes nobody an acknowledgement for it.
    Keys taken = keys;
    taken.unacked.clear();
    const auto wipeTaken = qScopeGuard([&taken] { taken.wipe(); });

    // Never back to an older pair; of two of one version, the preferred one on every device.
    // Whatever is not kept stays readable: its SK joins the ring.
    if (exists(accountId)) {
        Keys held = load(accountId, masterKey);
        const auto wipeHeld = qScopeGuard([&held] { held.wipe(); });
        if (held.isValid()) {
            const bool older = keys.version < held.version;
            const bool differs = keys.version == held.version
                && (!sameKey(keys.sk, held.sk) || !sameKey(keys.ck, held.ck));
            const bool keepHeld = keys.version == held.version && (!differs || !preferred(keys, held));

            if (older || keepHeld) {
                bool grew = mergeRing(held, keys);
                grew = addToRing(held, keys.sk, keys.version) || grew;
                if (grew && store(accountId, masterKey, held) && ringGrew) *ringGrew = true;
                return !older;
            }

            mergeRing(taken, held);
            addToRing(taken, held.sk, held.version);
        }
    }

    // A newer pair (or the preferred one of a version): its SK is one this device did not hold.
    const bool stored = store(accountId, masterKey, taken);
    if (stored && ringGrew) *ringGrew = true;
    return stored;
}

QJsonObject AccountKeys::toJson(const Keys& keys, bool withRing) {
    QJsonObject obj;
    obj["sk"] = QString::fromLatin1(keys.sk.toBase64());
    obj["ck"] = QString::fromLatin1(keys.ck.toBase64());
    obj["version"] = static_cast<double>(keys.version);
    if (withRing && !keys.ring.isEmpty()) {
        QJsonArray ring;
        for (const OldSk& old : keys.ring) {
            QJsonObject o;
            o["sk"] = QString::fromLatin1(old.sk.toBase64());
            o["version"] = static_cast<double>(old.version);
            ring.append(o);
        }
        obj["ring"] = ring;
    }
    return obj;
}

std::optional<AccountKeys::Keys> AccountKeys::fromJson(const QJsonObject& obj) {
    const std::optional<quint32> v = strictVersion(obj.value("version"));
    if (!v) return std::nullopt;

    std::optional<QByteArray> sk = strictKey(obj.value("sk"), kKeyBytes);
    if (!sk) return std::nullopt;
    std::optional<QByteArray> ck = strictKey(obj.value("ck"), kKeyBytes);
    if (!ck) {
        synapsys::crypto::wipeOwned(*sk);
        return std::nullopt;
    }

    Keys keys;
    keys.sk = *sk;
    keys.ck = *ck;
    keys.version = *v;
    synapsys::crypto::wipeOwned(*sk);
    synapsys::crypto::wipeOwned(*ck);

    // The older SKs: a malformed one is left out, not the whole pair.
    for (const QJsonValue& entry : obj.value("ring").toArray()) {
        const QJsonObject o = entry.toObject();
        const std::optional<quint32> oldVersion = strictVersion(o.value("version"));
        std::optional<QByteArray> oldSk = strictKey(o.value("sk"), kKeyBytes);
        if (oldVersion && oldSk && keys.ring.size() < kMaxRing) addToRing(keys, *oldSk, *oldVersion);
        if (oldSk) synapsys::crypto::wipeOwned(*oldSk);
    }
    return keys;
}

void AccountKeys::remove(const QString& accountId) {
    const QString path = pathFor(accountId);
    if (!path.isEmpty()) LocalVault::removeFile(path);
}

QString AccountKeys::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("dm_account_keys_"), accountId);
}

bool AccountKeys::store(const QString& accountId, const QByteArray& masterKey, const Keys& keys) {
    if (!keys.isValid()) return false;

    QJsonObject obj = toJson(keys, true);
    if (!keys.unacked.isEmpty()) obj["unacked"] = QJsonArray::fromStringList(keys.unacked);
    QByteArray plain = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    try {
        const QJsonObject sealed = LocalVault::seal(masterKey, plain);
        synapsys::crypto::wipeOwned(plain);
        LocalVault::writeJsonAtomically(pathFor(accountId), sealed);
    } catch (const std::exception& e) {
        synapsys::crypto::wipeOwned(plain);
        qWarning() << "Account keys could not be written:" << e.what();
        return false;
    }
    return true;
}

} // namespace synapsys::network
