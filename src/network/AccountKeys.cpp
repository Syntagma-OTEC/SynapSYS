#include "AccountKeys.h"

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
    void wipeBytes(QByteArray& bytes) {
        if (!bytes.isEmpty()) sodium_memzero(bytes.data(), static_cast<size_t>(bytes.size()));
        bytes.clear();
    }

    /** @brief Base64 of exactly @p size bytes, or nothing. */
    std::optional<QByteArray> strictKey(const QJsonValue& value, int size) {
        if (!value.isString()) return std::nullopt;
        auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || decoded.decoded.size() != size) {
            if (decoded) wipeBytes(*decoded);
            return std::nullopt;
        }
        return *decoded;
    }
}

bool AccountKeys::Keys::isValid() const {
    return sk.size() == kKeyBytes && ck.size() == kKeyBytes && version >= 1;
}

void AccountKeys::Keys::wipe() {
    wipeBytes(sk);
    wipeBytes(ck);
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
    wipeBytes(plain);

    std::optional<Keys> keys = fromJson(obj);
    if (!keys) return Keys{};

    // Who has not acknowledged it yet: device ids only.
    for (const QJsonValue& v : obj.value("unacked").toArray())
        if (LocalVault::isDeviceId(v.toString()) && !keys->unacked.contains(v.toString())) keys->unacked << v.toString();
    return *keys;
}

AccountKeys::Keys AccountKeys::replace(const QString& accountId, const QByteArray& masterKey, quint32 listVersion,
                                       const QStringList& unacked) {
    Keys old = load(accountId, masterKey);
    if (!old.isValid()) return {};

    // The list's version; never one a pair had already.
    Keys next = fresh(std::max(listVersion, old.version + 1));
    next.unacked = unacked;
    old.wipe();

    if (!store(accountId, masterKey, next)) {
        next.wipe();
        return {};
    }
    return next;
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

bool AccountKeys::import(const QString& accountId, const QByteArray& masterKey, const Keys& keys) {
    if (!keys.isValid() || pathFor(accountId).isEmpty()) return false;

    // Never back to an older pair; of two of one version, the preferred one on every device.
    if (exists(accountId)) {
        Keys held = load(accountId, masterKey);
        if (held.isValid()) {
            const bool older = keys.version < held.version;
            const bool differs = keys.version == held.version
                && (sodium_memcmp(keys.sk.constData(), held.sk.constData(), kKeyBytes) != 0
                    || sodium_memcmp(keys.ck.constData(), held.ck.constData(), kKeyBytes) != 0);
            const bool keepHeld = keys.version == held.version && (!differs || !preferred(keys, held));
            held.wipe();
            if (older) return false;
            if (keepHeld) return true;
        }
    }

    // Taken from another device: this one owes nobody an acknowledgement for it.
    Keys taken = keys;
    taken.unacked.clear();
    return store(accountId, masterKey, taken);
}

QJsonObject AccountKeys::toJson(const Keys& keys) {
    QJsonObject obj;
    obj["sk"] = QString::fromLatin1(keys.sk.toBase64());
    obj["ck"] = QString::fromLatin1(keys.ck.toBase64());
    obj["version"] = static_cast<double>(keys.version);
    return obj;
}

std::optional<AccountKeys::Keys> AccountKeys::fromJson(const QJsonObject& obj) {
    const QJsonValue version = obj.value("version");
    if (!version.isDouble()) return std::nullopt;
    const double v = version.toDouble();
    if (v < 1 || v > 4294967295.0 || v != static_cast<double>(static_cast<qint64>(v))) return std::nullopt;

    std::optional<QByteArray> sk = strictKey(obj.value("sk"), kKeyBytes);
    if (!sk) return std::nullopt;
    std::optional<QByteArray> ck = strictKey(obj.value("ck"), kKeyBytes);
    if (!ck) {
        wipeBytes(*sk);
        return std::nullopt;
    }

    Keys keys;
    keys.sk = *sk;
    keys.ck = *ck;
    keys.version = static_cast<quint32>(v);
    wipeBytes(*sk);
    wipeBytes(*ck);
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

    QJsonObject obj = toJson(keys);
    if (!keys.unacked.isEmpty()) obj["unacked"] = QJsonArray::fromStringList(keys.unacked);
    QByteArray plain = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    try {
        const QJsonObject sealed = LocalVault::seal(masterKey, plain);
        wipeBytes(plain);
        LocalVault::writeJsonAtomically(pathFor(accountId), sealed);
    } catch (const std::exception& e) {
        wipeBytes(plain);
        qWarning() << "Account keys could not be written:" << e.what();
        return false;
    }
    return true;
}

} // namespace synapsys::network
