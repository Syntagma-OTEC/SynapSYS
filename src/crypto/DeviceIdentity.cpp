#include "DeviceIdentity.h"

#include "src/vault/LocalVault.h"
#include "src/shared/SecureProtocol.h"

#include <sodium.h>

#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSysInfo>

#include <exception>

namespace synapsys::network {

bool DeviceIdentity::Device::isValid() const {
    return model::ids::isDeviceId(deviceId)
        && signPublicKey.size() == crypto_sign_PUBLICKEYBYTES
        && signSecretKey.size() == crypto_sign_SECRETKEYBYTES
        && deviceIdFor(signPublicKey) == deviceId;
}

void DeviceIdentity::Device::wipeSecret() {
    if (!signSecretKey.isEmpty()) {
        signSecretKey.detach();
        sodium_memzero(signSecretKey.data(), static_cast<size_t>(signSecretKey.size()));
    }
    signSecretKey.clear();
}

QByteArray DeviceIdentity::Device::signHello(const QByteArray& serverIdentityKey, const QString& userId,
                                             const QByteArray& nonce) const {
    if (!isValid() || serverIdentityKey.size() != crypto_sign_PUBLICKEYBYTES || nonce.size() != 32 || userId.isEmpty())
        return {};

    const QByteArray message = deviceHelloMessage(serverIdentityKey, userId.toLatin1(), deviceId.toLatin1(), nonce);
    QByteArray signature(crypto_sign_BYTES, '\0');
    crypto_sign_detached(reinterpret_cast<unsigned char*>(signature.data()), nullptr,
                         reinterpret_cast<const unsigned char*>(message.constData()),
                         static_cast<unsigned long long>(message.size()),
                         reinterpret_cast<const unsigned char*>(signSecretKey.constData()));
    return signature;
}

QString DeviceIdentity::deviceIdFor(const QByteArray& signPublicKey) {
    if (signPublicKey.size() != crypto_sign_PUBLICKEYBYTES) return {};

    // The tag first, without a terminator, then the key: the server hashes the same bytes.
    static const QByteArray tag = QByteArrayLiteral("SynapSYS/dm/device-id/v1");
    unsigned char out[16];
    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, sizeof(out));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(tag.constData()),
                              static_cast<unsigned long long>(tag.size()));
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(signPublicKey.constData()),
                              static_cast<unsigned long long>(signPublicKey.size()));
    crypto_generichash_final(&state, out, sizeof(out));
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
}

QString DeviceIdentity::currentPlatform() {
    const QString os = QSysInfo::productType();
    const QString kernel = QSysInfo::kernelType();

    if (os == QLatin1String("windows") || kernel == QLatin1String("winnt")) return QStringLiteral("windows");
    if (os == QLatin1String("macos") || os == QLatin1String("osx") || kernel == QLatin1String("darwin"))
        return QStringLiteral("macos");
    if (kernel == QLatin1String("linux")) return QStringLiteral("linux");
    return QStringLiteral("other");
}

bool DeviceIdentity::isPlatform(const QString& platform) {
    return platform == QLatin1String("linux") || platform == QLatin1String("windows")
        || platform == QLatin1String("macos") || platform == QLatin1String("other");
}

QString DeviceIdentity::cleanName(const QString& name) {
    QString out;
    out.reserve(name.size());
    for (const QChar c : name) {
        // Shown in lists and pills: no line breaks, no direction overrides.
        if (c.isSpace()) { out += QLatin1Char(' '); continue; }
        if (c.category() == QChar::Other_Control || c.category() == QChar::Other_Format) continue;
        out += c;
    }
    out = out.simplified();

    // Never half a surrogate pair at the cut.
    if (out.size() > kMaxNameLength) {
        int cut = kMaxNameLength;
        if (out.at(cut - 1).isHighSurrogate()) --cut;
        out.truncate(cut);
    }
    return out.trimmed();
}

QString DeviceIdentity::randomHexId() {
    unsigned char raw[16];
    randombytes_buf(raw, sizeof(raw));
    const QString id = QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(raw), sizeof(raw)).toHex());
    sodium_memzero(raw, sizeof(raw));
    return id;
}

bool DeviceIdentity::exists(const QString& accountId) {
    const QString path = pathFor(accountId);
    return !path.isEmpty() && QFile::exists(path);
}

DeviceIdentity::FileState DeviceIdentity::read(const QString& accountId, const QByteArray& masterKey, Device& out) {
    out = Device();
    const QString path = pathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return FileState::Missing;

    QByteArray plain;
    try {
        plain = LocalVault::open(masterKey, LocalVault::readJson(path));
    } catch (const std::exception& e) {
        qWarning() << "Device file could not be opened:" << e.what();
        return FileState::Unreadable;
    }
    const QJsonObject obj = QJsonDocument::fromJson(plain).object();
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    out.name = cleanName(obj.value("name").toString());
    const QString platform = obj.value("platform").toString();
    out.platform = isPlatform(platform) ? platform : QStringLiteral("other");

    // Read strictly: an id of another shape would name other files, and one
    // its key does not hash to is a file from before device keys.
    out.deviceId = obj.value("deviceId").toString();
    out.signPublicKey = QByteArray::fromBase64(obj.value("signPublicKey").toString().toLatin1());
    out.signSecretKey = QByteArray::fromBase64(obj.value("signSecretKey").toString().toLatin1());

    // The secret half has to belong to the public one.
    bool pairs = false;
    if (out.signSecretKey.size() == crypto_sign_SECRETKEYBYTES && out.signPublicKey.size() == crypto_sign_PUBLICKEYBYTES) {
        unsigned char pk[crypto_sign_PUBLICKEYBYTES];
        crypto_sign_ed25519_sk_to_pk(pk, reinterpret_cast<const unsigned char*>(out.signSecretKey.constData()));
        pairs = sodium_memcmp(pk, out.signPublicKey.constData(), sizeof(pk)) == 0;
    }
    if (!pairs || !out.isValid()) {
        out.wipeSecret();
        out.deviceId.clear();
        out.signPublicKey.clear();
        return FileState::BeforeKeys;
    }
    return FileState::Usable;
}

DeviceIdentity::Device DeviceIdentity::load(const QString& accountId, const QByteArray& masterKey) {
    Device out;
    if (read(accountId, masterKey, out) != FileState::Usable) return {};
    return out;
}

DeviceIdentity::Device DeviceIdentity::loadOrCreate(const QString& accountId, const QByteArray& masterKey, bool* renewed) {
    if (renewed) *renewed = false;
    if (pathFor(accountId).isEmpty() || masterKey.size() != crypto_secretbox_KEYBYTES) return {};

    // One that exists and does not open stays as it is: replacing it would
    // make this a new device behind the user's back.
    Device found;
    const FileState state = read(accountId, masterKey, found);
    if (state == FileState::Usable) return found;
    if (state == FileState::Unreadable) return {};

    // None yet, or one from before device keys, which no server takes any
    // more: a key pair, and the id it names. A name the user gave stays.
    Device made;
    unsigned char pk[crypto_sign_PUBLICKEYBYTES];
    unsigned char sk[crypto_sign_SECRETKEYBYTES];
    crypto_sign_keypair(pk, sk);
    made.signPublicKey = QByteArray(reinterpret_cast<const char*>(pk), sizeof(pk));
    made.signSecretKey = QByteArray(reinterpret_cast<const char*>(sk), sizeof(sk));
    sodium_memzero(sk, sizeof(sk));
    made.deviceId = deviceIdFor(made.signPublicKey);
    made.platform = currentPlatform();
    made.name = state == FileState::BeforeKeys && !found.name.isEmpty() ? found.name
                                                                         : cleanName(QSysInfo::machineHostName());

    if (!store(accountId, masterKey, made)) {
        made.wipeSecret();
        return {};
    }
    if (state == FileState::BeforeKeys) {
        qInfo() << "A device file from before device keys was replaced by a new device identity";
        if (renewed) *renewed = true;
    }
    return made;
}

bool DeviceIdentity::setName(const QString& accountId, const QByteArray& masterKey, const QString& name) {
    Device device = load(accountId, masterKey);
    if (!device.isValid()) return false;

    device.name = cleanName(name);
    const bool ok = store(accountId, masterKey, device);
    device.wipeSecret();
    return ok;
}

void DeviceIdentity::remove(const QString& accountId) {
    const QString path = pathFor(accountId);
    if (!path.isEmpty()) LocalVault::removeFile(path);
}

QString DeviceIdentity::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("dm_device_"), accountId);
}

bool DeviceIdentity::store(const QString& accountId, const QByteArray& masterKey, const Device& device) {
    if (!device.isValid()) return false;

    QJsonObject obj;
    obj["deviceId"] = device.deviceId;
    obj["name"] = device.name;
    obj["platform"] = device.platform;
    obj["signPublicKey"] = QString::fromLatin1(device.signPublicKey.toBase64());
    QByteArray secretB64 = device.signSecretKey.toBase64();
    obj["signSecretKey"] = QString::fromLatin1(secretB64);
    sodium_memzero(secretB64.data(), static_cast<size_t>(secretB64.size()));
    QByteArray plain = QJsonDocument(obj).toJson(QJsonDocument::Compact);

    try {
        const QJsonObject sealed = LocalVault::seal(masterKey, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(accountId), sealed);
    } catch (const std::exception& e) {
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        qWarning() << "Device file could not be written:" << e.what();
        return false;
    }
    return true;
}

} // namespace synapsys::network
