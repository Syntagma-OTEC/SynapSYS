#include "DeviceNames.h"

#include "src/crypto/DeviceIdentity.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"

#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

namespace synapsys::network {

QMap<QString, DeviceNames::Entry> DeviceNames::load(const QString& accountId, const QByteArray& masterKey) {
    QMap<QString, Entry> out;
    const QString path = pathFor(accountId);
    if (path.isEmpty() || !QFile::exists(path)) return out;

    QJsonObject obj;
    try {
        obj = SealedFiles::readSealed(path, masterKey).object().value("devices").toObject();
    } catch (const std::exception& e) {
        qWarning() << "Device names could not be opened:" << e.what();
        return out;
    }

    for (auto it = obj.constBegin(); it != obj.constEnd() && out.size() < kMaxEntries; ++it) {
        if (!model::ids::isDeviceId(it.key())) continue;
        const QJsonObject e = it.value().toObject();
        const QString platform = e.value("platform").toString();
        out.insert(it.key(), { DeviceIdentity::cleanName(e.value("name").toString()),
                               DeviceIdentity::isPlatform(platform) ? platform : QString() });
    }
    return out;
}

bool DeviceNames::store(const QString& accountId, const QByteArray& masterKey, const QMap<QString, Entry>& names) {
    const QString path = pathFor(accountId);
    if (path.isEmpty()) return false;

    QJsonObject devices;
    for (auto it = names.constBegin(); it != names.constEnd() && devices.size() < kMaxEntries; ++it) {
        if (!model::ids::isDeviceId(it.key())) continue;
        QJsonObject e{ {"name", DeviceIdentity::cleanName(it->name)} };
        if (DeviceIdentity::isPlatform(it->platform)) e["platform"] = it->platform;
        devices.insert(it.key(), e);
    }

    try {
        SealedFiles::writeSealed(path, masterKey, QJsonDocument(QJsonObject{ {"devices", devices} }));
    } catch (const std::exception& e) {
        qWarning() << "Device names could not be written:" << e.what();
        return false;
    }
    return true;
}

bool DeviceNames::set(const QString& accountId, const QByteArray& masterKey, const QString& deviceId,
                      const QString& name, const QString& platform) {
    if (!model::ids::isDeviceId(deviceId)) return false;
    QMap<QString, Entry> names = load(accountId, masterKey);
    Entry& e = names[deviceId];
    e.name = DeviceIdentity::cleanName(name);
    if (DeviceIdentity::isPlatform(platform)) e.platform = platform;
    return store(accountId, masterKey, names);
}

void DeviceNames::keepOnly(const QString& accountId, const QByteArray& masterKey, const QStringList& listed) {
    QMap<QString, Entry> names = load(accountId, masterKey);
    bool changed = false;
    for (auto it = names.begin(); it != names.end();) {
        if (listed.contains(it.key())) {
            ++it;
            continue;
        }
        it = names.erase(it);
        changed = true;
    }
    if (changed) store(accountId, masterKey, names);
}

void DeviceNames::remove(const QString& accountId) {
    const QString path = pathFor(accountId);
    if (!path.isEmpty()) SealedFiles::removeFile(path);
}

QString DeviceNames::pathFor(const QString& accountId) {
    return AccountFiles::accountFile(QStringLiteral("dm_device_names_"), accountId);
}

} // namespace synapsys::network
