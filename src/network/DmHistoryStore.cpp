#include "DmHistoryStore.h"

#include "LocalVault.h"

#include <sodium.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QThreadPool>
#include <algorithm>
#include <stdexcept>

namespace synapsys::network {

namespace {
    /**
     * @brief One conversation, opened, as the UI thread last left it.
     *
     * Reading, opening and parsing the whole file again for every message
     * that came grew with the conversation; a peer sending fast made each
     * message cost more than the last. Kept open here instead, for the
     * session; logging out drops it (closeAll()).
     */
    struct Open {
        QByteArray keyTag;                            ///< Which master key it was opened with.
        QVector<DmHistoryStore::MessageRecord> records;
        QSet<QString> ids;                            ///< The messages' ids, for containsId().
        qint64 chars = 0;                             ///< Characters of text, against kMaxChars.
        quint64 used = 0;                             ///< For dropping the least recently used.
    };

    /** @brief Most conversations kept open at once; the rest are read again when wanted. */
    constexpr int kMaxOpen = 16;

    QHash<QString, Open>& opened() {
        static QHash<QString, Open> map;
        return map;
    }

    quint64 nextUse() {
        static quint64 n = 0;
        return ++n;
    }

    /** @brief A short fingerprint of a master key, so one opened with another key is never handed out. */
    QByteArray keyTagOf(const QByteArray& masterKey) {
        QByteArray tag(16, 0);
        crypto_generichash(reinterpret_cast<unsigned char*>(tag.data()), static_cast<size_t>(tag.size()),
                           reinterpret_cast<const unsigned char*>(masterKey.constData()),
                           static_cast<unsigned long long>(masterKey.size()), nullptr, 0);
        return tag;
    }

    /** @brief What waits to be written, per file: only the newest state of each. */
    struct Pending {
        QByteArray masterKey;
        QVector<DmHistoryStore::MessageRecord> records;
    };

    QMutex& pendingLock() {
        static QMutex lock;
        return lock;
    }

    QHash<QString, Pending>& pendingWrites() {
        static QHash<QString, Pending> map;
        return map;
    }

    /** @brief One thread, so the writes of a file happen in the order they were asked for. */
    QThreadPool& writer() {
        static QThreadPool* pool = [] {
            auto* p = new QThreadPool();
            p->setMaxThreadCount(1);

            // Whatever waits is on disk before the process goes.
            if (QCoreApplication* app = QCoreApplication::instance())
                QObject::connect(app, &QCoreApplication::aboutToQuit, app, [p] { p->waitForDone(); });
            return p;
        }();
        return *pool;
    }

    /**
     * @brief Drops the oldest records past kMaxRecords or kMaxChars.
     *
     * Bounded, so no peer can grow the file, and each write of it, without
     * end; no conversation anyone reads back needs more.
     */
    void trimOldest(Open& open) {
        qsizetype drop = 0;
        qint64 chars = open.chars;
        while (drop < open.records.size()
               && (open.records.size() - drop > DmHistoryStore::kMaxRecords || chars > DmHistoryStore::kMaxChars)) {
            const auto& r = open.records.at(drop);
            chars -= r.plaintext.size();
            if (r.event.isEmpty()) open.ids.remove(r.id);
            ++drop;
        }
        if (drop == 0) return;

        open.records.remove(0, drop);
        open.chars = chars;
    }
}

QVector<DmHistoryStore::MessageRecord> DmHistoryStore::load(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey) {
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return {};

    const QByteArray tag = keyTagOf(masterKey);
    if (auto it = opened().find(path); it != opened().end() && it->keyTag == tag) {
        it->used = nextUse();
        return it->records;
    }

    // Not open, or opened with another key: from the file, once what waits
    // to be written to it is there.
    flushWrites();
    QVector<MessageRecord> result = readFile(path, masterKey);
    keepOpen(path, tag, result);
    return result;
}

QVector<DmHistoryStore::MessageRecord> DmHistoryStore::readFile(const QString& path, const QByteArray& masterKey) {
    QVector<MessageRecord> result;
    if (!QFile::exists(path)) return result;

    const QJsonObject obj = LocalVault::readJson(path);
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
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return;

    // Added to the open conversation as it is, not to a copy of all of it:
    // what a message costs here does not grow with the conversation.
    load(ownAccountId, peerUserId, masterKey);
    Open& open = opened()[path];

    MessageRecord record = msg;
    if (record.arrivedAtMs == 0) record.arrivedAtMs = QDateTime::currentMSecsSinceEpoch();
    if (record.event.isEmpty() && !record.id.isEmpty()) open.ids.insert(record.id);
    open.chars += record.plaintext.size();
    open.records.push_back(record);
    trimOldest(open);

    scheduleWrite(path, masterKey, open.records);
}

bool DmHistoryStore::containsId(const QString& ownAccountId, const QString& peerUserId,
                                const QByteArray& masterKey, const QString& id)
{
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty() || id.isEmpty()) return false;

    load(ownAccountId, peerUserId, masterKey);
    const auto it = opened().constFind(path);
    return it != opened().constEnd() && it->ids.contains(id);
}

void DmHistoryStore::remove(const QString& ownAccountId, const QString& peerUserId) {
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return;

    // Nothing still waiting may write it back after it is gone.
    {
        const QMutexLocker locked(&pendingLock());
        pendingWrites().remove(path);
    }
    writer().waitForDone();

    opened().remove(path);
    QFile::remove(path);
}

void DmHistoryStore::flushWrites() {
    writer().waitForDone();
}

void DmHistoryStore::closeAll() {
    // Written out, then the plaintext dropped from memory. Dropped, not
    // wiped: the strings are shared with what the views held, and wiping a
    // copy made to wipe it would only double the memory for nothing.
    flushWrites();
    opened().clear();
}

void DmHistoryStore::keepOpen(const QString& path, const QByteArray& keyTag, const QVector<MessageRecord>& records) {
    if (!opened().contains(path) && opened().size() >= kMaxOpen) {
        auto oldest = opened().begin();
        for (auto it = opened().begin(); it != opened().end(); ++it)
            if (it->used < oldest->used) oldest = it;
        opened().erase(oldest);
    }

    Open& open = opened()[path];
    open.keyTag = keyTag;
    open.records = records;
    open.ids.clear();
    open.chars = 0;
    for (const auto& r : records) {
        if (r.event.isEmpty() && !r.id.isEmpty()) open.ids.insert(r.id);
        open.chars += r.plaintext.size();
    }
    open.used = nextUse();
    trimOldest(open);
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
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return;

    keepOpen(path, keyTagOf(masterKey), messages);
    scheduleWrite(path, masterKey, opened()[path].records);
}

void DmHistoryStore::scheduleWrite(const QString& path, const QByteArray& masterKey,
                                   const QVector<MessageRecord>& records)
{
    // Written on the writer thread: sealing and writing the whole file is the
    // slow part. Only the newest state of a file is written, however many
    // came while the one before was being written.
    bool scheduled = false;
    {
        const QMutexLocker locked(&pendingLock());
        scheduled = pendingWrites().contains(path);
        pendingWrites().insert(path, Pending{ QByteArray(masterKey.constData(), masterKey.size()), records });
    }
    if (scheduled) return;

    writer().start([path] {
        Pending pending;
        {
            const QMutexLocker locked(&pendingLock());
            if (!pendingWrites().contains(path)) return;
            pending = pendingWrites().take(path);
        }

        try {
            writeFile(path, pending.masterKey, pending.records);
        } catch (const std::exception& e) {
            qWarning() << "DM history could not be written:" << e.what();
        }
        sodium_memzero(pending.masterKey.data(), static_cast<size_t>(pending.masterKey.size()));
    });
}

void DmHistoryStore::writeFile(const QString& path, const QByteArray& masterKey, const QVector<MessageRecord>& messages) {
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

    LocalVault::writeJsonAtomically(path, obj);
}

QString DmHistoryStore::pathFor(const QString& ownAccountId, const QString& peerUserId) {
    return LocalVault::accountFile(QStringLiteral("dm_history_"), ownAccountId, peerUserId);
}

} // namespace synapsys::network
