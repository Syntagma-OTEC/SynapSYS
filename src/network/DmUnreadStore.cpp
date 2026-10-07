#include "DmUnreadStore.h"
#include "LocalVault.h"

#include <sodium.h>
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

namespace synapsys::network {

QHash<QString, int> DmUnreadStore::load(const QString& ownAccountId, const QByteArray& masterKey) {
    QHash<QString, int> counts;
    const QString path = pathFor(ownAccountId);
    if (masterKey.isEmpty() || !QFile::exists(path)) return counts;

    try {
        const QJsonObject envelope = LocalVault::readJson(path);
        if (!envelope.contains("cipher")) return counts;
        QByteArray plain = LocalVault::open(masterKey, envelope);
        const QJsonObject obj = QJsonDocument::fromJson(plain).object();
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

        for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
            if (it.value().toInt() > 0) counts.insert(it.key(), it.value().toInt());
    } catch (const std::exception& e) {
        qWarning() << "DmUnreadStore: could not open saved counts:" << e.what();
    }

    return counts;
}

void DmUnreadStore::save(const QString& ownAccountId, const QByteArray& masterKey, const QHash<QString, int>& counts) {
    if (masterKey.isEmpty()) return;

    QJsonObject obj;
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
        if (it.value() > 0) obj.insert(it.key(), it.value());

    // Losing a save costs a badge, not a message, so it is not fatal.
    try {
        QByteArray plain = QJsonDocument(obj).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(ownAccountId), envelope);
    } catch (const std::exception& e) {
        qWarning() << "DmUnreadStore: could not save counts:" << e.what();
    }
}

QString DmUnreadStore::pathFor(const QString& ownAccountId) {
    return LocalVault::accountFile(QStringLiteral("dm_unread_"), ownAccountId);
}

}
