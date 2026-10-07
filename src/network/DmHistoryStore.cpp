#include "DmHistoryStore.h"

#include "LocalVault.h"

#include <sodium.h>

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <stdexcept>

namespace synapsys::network {

QVector<DmHistoryStore::MessageRecord> DmHistoryStore::load(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey) {
    QVector<MessageRecord> result;
    if (!QFile::exists(pathFor(ownAccountId, peerUserId))) return result;

    const QJsonObject obj = LocalVault::readJson(pathFor(ownAccountId, peerUserId));
    if (!obj.contains("cipher")) return result;

    QByteArray plain = LocalVault::open(masterKey, obj);
    QJsonArray arr = QJsonDocument::fromJson(plain).array();
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    for (const QJsonValue& v : arr) {
        QJsonObject m = v.toObject();
        QVector<synapsys::model::Reaction> reactions;
        for (const QJsonValue& r : m["react"].toArray()) {
            synapsys::model::Reaction reaction{ r.toObject()["k"].toString(), {} };
            for (const QJsonValue& u : r.toObject()["u"].toArray())
                if (const quint64 id = u.toString().toULongLong(); id != 0 && !reaction.users.contains(id)) reaction.users.append(id);
            if (!reaction.key.isEmpty() && !reaction.users.isEmpty()) reactions.append(reaction);
        }

        result.push_back({
            m["from"].toString(),
            m["to"].toString(),
            m["text"].toString(),
            m["ts"].toString().toLongLong(),
            m["edited"].toBool(false),
            m["event"].toString(),
            m["id"].toString(),
            m["at"].toString().toLongLong(),
            m["pinAt"].toString().toLongLong(),
            m["pinBy"].toString(),
            reactions
        });
    }

    return result;
}

void DmHistoryStore::appendMessage(const QString& ownAccountId, const QString& peerUserId,
                           const QByteArray& masterKey, const MessageRecord& msg)
{
    QVector<MessageRecord> existing = load(ownAccountId, peerUserId, masterKey);
    existing.push_back(msg);
    if (existing.last().arrivedAtMs == 0) existing.last().arrivedAtMs = QDateTime::currentMSecsSinceEpoch();
    save(ownAccountId, peerUserId, masterKey, existing);
}

void DmHistoryStore::remove(const QString& ownAccountId, const QString& peerUserId) {
    QFile::remove(pathFor(ownAccountId, peerUserId));
}

namespace {
    /** @brief Whether @p m is the message @p authorUserId wrote under @p id. */
    bool isMessage(const DmHistoryStore::MessageRecord& m, const QString& authorUserId, const QString& id) {
        return m.event.isEmpty() && m.fromUserId == authorUserId && m.id == id;
    }
}

bool DmHistoryStore::editMessage(const QString& ownAccountId, const QString& peerUserId,
                         const QByteArray& masterKey, const QString& authorUserId,
                         const QString& id, const QString& newPlaintext)
{
    QVector<MessageRecord> existing = load(ownAccountId, peerUserId, masterKey);
    bool found = false;
    for (auto& m : existing) {
        if (isMessage(m, authorUserId, id)) {
            m.plaintext = newPlaintext;
            m.edited = true;
            found = true;
            break;
        }
    }

    if (!found) return false;
    save(ownAccountId, peerUserId, masterKey, existing);
    return true;
}

bool DmHistoryStore::setPinned(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                               const QString& id, qint64 pinnedAtMs, const QString& pinnedBy)
{
    if (id.isEmpty()) return false;

    QVector<MessageRecord> existing = load(ownAccountId, peerUserId, masterKey);
    for (auto& m : existing) {
        if (!m.event.isEmpty() || m.id != id) continue;
        if ((m.pinnedAtMs != 0) == (pinnedAtMs != 0)) return false;
        m.pinnedAtMs = pinnedAtMs;
        m.pinnedBy = pinnedAtMs != 0 ? pinnedBy : QString();
        save(ownAccountId, peerUserId, masterKey, existing);
        return true;
    }

    return false;
}

bool DmHistoryStore::setReaction(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                                 const QString& id, const QString& key, quint64 user, bool on, int maxKinds, bool* found)
{
    if (found) *found = false;
    if (id.isEmpty() || key.isEmpty() || user == 0) return false;

    QVector<MessageRecord> existing = load(ownAccountId, peerUserId, masterKey);
    for (auto& m : existing) {
        if (!m.event.isEmpty() || m.id != id) continue;
        if (found) *found = true;
        synapsys::model::Message probe;
        probe.setReactions(m.reactions);
        const bool known = std::any_of(m.reactions.cbegin(), m.reactions.cend(),
                                       [&key](const synapsys::model::Reaction& r) { return r.key == key; });
        if (on && !known && m.reactions.size() >= maxKinds) return false;
        if (!probe.setReaction(key, user, on)) return false;
        m.reactions = probe.reactions();
        save(ownAccountId, peerUserId, masterKey, existing);
        return true;
    }

    return false;
}

bool DmHistoryStore::deleteMessageRecord(const QString& ownAccountId, const QString& peerUserId,
                                 const QByteArray& masterKey, const QString& authorUserId,
                                 const QString& id)
{
    QVector<MessageRecord> existing = load(ownAccountId, peerUserId, masterKey);
    int before = existing.size();
    existing.erase(std::remove_if(existing.begin(), existing.end(),
        [&](const MessageRecord& m) { return isMessage(m, authorUserId, id); }), existing.end());
    if (existing.size() == before) return false;
    save(ownAccountId, peerUserId, masterKey, existing);
    return true;
}

// --- Persistence and paths ---

void DmHistoryStore::save(const QString& ownAccountId, const QString& peerUserId,
                  const QByteArray& masterKey, const QVector<MessageRecord>& messages)
{
    QJsonArray arr;
    for (const auto& m : messages) {
        QJsonObject o;
        o["from"] = m.fromUserId;
        o["to"]   = m.toUserId;
        o["text"] = m.plaintext;
        o["ts"]   = QString::number(m.timestampMs);
        o["edited"] = m.edited;
        if (!m.event.isEmpty()) o["event"] = m.event;
        if (!m.id.isEmpty()) o["id"] = m.id;
        if (m.arrivedAtMs != 0) o["at"] = QString::number(m.arrivedAtMs);
        if (m.pinnedAtMs != 0) {
            o["pinAt"] = QString::number(m.pinnedAtMs);
            o["pinBy"] = m.pinnedBy;
        }
        if (!m.reactions.isEmpty()) {
            QJsonArray reactions;
            for (const auto& r : m.reactions) {
                QJsonArray users;
                for (quint64 u : r.users) users.append(QString::number(u));
                reactions.append(QJsonObject{ {"k", r.key}, {"u", users} });
            }
            o["react"] = reactions;
        }
        arr.push_back(o);
    }

    QByteArray plain = QJsonDocument(arr).toJson(QJsonDocument::Compact);

    const QJsonObject obj = LocalVault::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    LocalVault::writeJsonAtomically(pathFor(ownAccountId, peerUserId), obj);
}

QString DmHistoryStore::pathFor(const QString& ownAccountId, const QString& peerUserId) {
    return LocalVault::accountFile(QStringLiteral("dm_history_"), ownAccountId, peerUserId);
}

} // namespace synapsys::network
