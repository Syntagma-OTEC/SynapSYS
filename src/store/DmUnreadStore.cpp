#include "DmUnreadStore.h"
#include "src/vault/LocalVault.h"

#include <sodium.h>
#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace synapsys::network {

namespace {
    /** @brief The file's object; empty when there is none or it will not open. */
    QJsonObject openFile(const QString& path, const QByteArray& masterKey) {
        if (masterKey.isEmpty() || !QFile::exists(path)) return {};
        try {
            const QJsonObject envelope = LocalVault::readJson(path);
            if (!envelope.contains("cipher")) return {};
            QByteArray plain = LocalVault::open(masterKey, envelope);
            const QJsonObject obj = QJsonDocument::fromJson(plain).object();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
            return obj;
        } catch (const std::exception& e) {
            qWarning() << "DmUnreadStore: could not open saved counts:" << e.what();
            return {};
        }
    }
}

QHash<QString, int> DmUnreadStore::load(const QString& ownAccountId, const QByteArray& masterKey) {
    QHash<QString, int> counts;
    const QJsonObject obj = openFile(pathFor(ownAccountId), masterKey);

    // The positions and timestamps are under "~" keys, never a count.
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
        if (!it.key().startsWith(QLatin1Char('~')) && it.value().toInt() > 0) counts.insert(it.key(), it.value().toInt());
    return counts;
}

DmUnreadStore::Extra DmUnreadStore::loadExtra(const QString& ownAccountId, const QByteArray& masterKey) {
    Extra extra;
    const QJsonObject obj = openFile(pathFor(ownAccountId), masterKey);

    const QJsonObject positions = obj.value("~pos").toObject();
    for (auto it = positions.constBegin(); it != positions.constEnd(); ++it) {
        const QJsonArray a = it.value().toArray();
        const qint64 ts = static_cast<qint64>(a.at(0).toDouble());
        if (a.size() == 2 && ts > 0 && a.at(1).isString()) extra.positions.insert(it.key(), { ts, a.at(1).toString().left(64) });
    }

    const QJsonObject stamps = obj.value("~ts").toObject();
    for (auto it = stamps.constBegin(); it != stamps.constEnd(); ++it) {
        QList<qint64> list;
        for (const QJsonValue& v : it.value().toArray())
            if (v.toDouble() > 0 && list.size() < kMaxUnreadTs) list.append(static_cast<qint64>(v.toDouble()));
        if (!list.isEmpty()) extra.unreadTs.insert(it.key(), list);
    }
    return extra;
}

void DmUnreadStore::save(const QString& ownAccountId, const QByteArray& masterKey, const QHash<QString, int>& counts,
                         const Extra& extra) {
    if (masterKey.isEmpty()) return;

    QJsonObject obj;
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
        if (it.value() > 0) obj.insert(it.key(), it.value());

    QJsonObject positions;
    for (auto it = extra.positions.constBegin(); it != extra.positions.constEnd(); ++it)
        positions.insert(it.key(), QJsonArray{ static_cast<double>(it->ts), it->id });
    if (!positions.isEmpty()) obj.insert("~pos", positions);

    QJsonObject stamps;
    for (auto it = extra.unreadTs.constBegin(); it != extra.unreadTs.constEnd(); ++it) {
        if (it->isEmpty()) continue;
        QJsonArray list;
        for (qint64 ts : it->mid(std::max<qsizetype>(0, it->size() - kMaxUnreadTs))) list.append(static_cast<double>(ts));
        stamps.insert(it.key(), list);
    }
    if (!stamps.isEmpty()) obj.insert("~ts", stamps);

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

int DmUnreadStore::readUpTo(Extra& extra, const QString& peerUserId, int count, qint64 positionTs, qint64 latestTs) {
    if (count <= 0) return 0;

    QList<qint64> stamps = extra.unreadTs.value(peerUserId);
    const int unknown = std::max(0, count - static_cast<int>(stamps.size()));
    const bool olderRead = stamps.isEmpty() ? latestTs > 0 && latestTs <= positionTs : stamps.first() <= positionTs;
    stamps.erase(std::remove_if(stamps.begin(), stamps.end(), [positionTs](qint64 ts) { return ts <= positionTs; }), stamps.end());
    if (stamps.isEmpty()) extra.unreadTs.remove(peerUserId);
    else extra.unreadTs.insert(peerUserId, stamps);

    return std::min(count, static_cast<int>(stamps.size()) + (olderRead ? 0 : unknown));
}

QString DmUnreadStore::pathFor(const QString& ownAccountId) {
    return LocalVault::accountFile(QStringLiteral("dm_unread_"), ownAccountId);
}

}
