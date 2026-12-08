#include "DmHistoryStore.h"
#include "src/store/PersonalNotes.h"

#include "DmSessionStore.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"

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
#include <QPointer>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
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
        QByteArray masterKey;                         ///< To seal it with when it is written; wiped when dropped.
        bool dirty = false;                           ///< Changed here, not yet handed to the writer.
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

            // Whatever waits, changed and not yet handed over too, is on disk before the process goes.
            if (QCoreApplication* app = QCoreApplication::instance())
                QObject::connect(app, &QCoreApplication::aboutToQuit, app, [p] {
                    DmHistoryStore::flushWrites();
                    p->waitForDone();
                });
            return p;
        }();
        return *pool;
    }

    /** @brief Set when a write on the writer thread failed; read and cleared by whenDurable(). */
    std::atomic<bool> g_writeFailed{ false };

    /** @brief How long a changed conversation waits for others before it is written: a burst is one write. */
    constexpr int kWriteDelayMs = 500;

    bool onGuiThread() {
        QCoreApplication* app = QCoreApplication::instance();
        return app && QThread::currentThread() == app->thread();
    }

    void wipeOpen(Open& open) {
        if (!open.masterKey.isEmpty()) sodium_memzero(open.masterKey.data(), static_cast<size_t>(open.masterKey.size()));
    }

    /** @brief What a prefetch read: the records, or that it could not. */
    struct Staged {
        QByteArray keyTag;
        QVector<DmHistoryStore::MessageRecord> records;
    };

    QMutex& stagedLock() {
        static QMutex lock;
        return lock;
    }

    QHash<QString, Staged>& stagedReads() {
        static QHash<QString, Staged> map;
        return map;
    }

    /** @brief Two threads that read and parse files nobody is waiting on yet. */
    QThreadPool& reader() {
        static QThreadPool* pool = [] {
            auto* p = new QThreadPool();
            p->setMaxThreadCount(2);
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

    // Read ahead of time, on another thread, when it was asked for (prefetch()).
    reader().waitForDone();
    {
        const QMutexLocker locked(&stagedLock());
        if (auto staged = stagedReads().find(path); staged != stagedReads().end()) {
            Staged taken = std::move(*staged);
            stagedReads().erase(staged);
            if (taken.keyTag == tag) {
                keepOpen(path, masterKey, taken.records);
                return taken.records;
            }
        }
    }

    QVector<MessageRecord> result = readFile(path, masterKey);
    keepOpen(path, masterKey, result);
    return result;
}

void DmHistoryStore::prefetch(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey) {
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty() || !QFile::exists(path)) return;

    // Already open, or already read ahead, or too much already: nothing.
    const QByteArray tag = keyTagOf(masterKey);
    if (auto it = opened().constFind(path); it != opened().constEnd() && it->keyTag == tag) return;
    {
        const QMutexLocker locked(&stagedLock());
        if (stagedReads().contains(path) || stagedReads().size() >= kMaxOpen) return;
        stagedReads().insert(path, Staged{ tag, {} });
    }

    // The file is not written to while it is neither open nor pending: only
    // an open conversation is ever written, and load() waits for this.
    QByteArray key(masterKey.constData(), masterKey.size());
    reader().start([path, key, tag]() mutable {
        QVector<MessageRecord> records;
        bool ok = true;
        try {
            records = readFile(path, key);
        } catch (const std::exception& e) {
            // Left for load() to meet again, and throw as it always did.
            qWarning() << "DM history could not be read ahead:" << e.what();
            ok = false;
        }
        sodium_memzero(key.data(), static_cast<size_t>(key.size()));

        const QMutexLocker locked(&stagedLock());
        if (!stagedReads().contains(path)) return;
        if (ok) stagedReads()[path].records = std::move(records);
        else stagedReads().remove(path);
    });
}

QVector<DmHistoryStore::MessageRecord> DmHistoryStore::loadFromDisk(const QString& ownAccountId, const QString& peerUserId,
                                                                    const QByteArray& masterKey) {
    return readFile(pathFor(ownAccountId, peerUserId), masterKey);
}

QVector<DmHistoryStore::MessageRecord> DmHistoryStore::readFile(const QString& path, const QByteArray& masterKey) {
    QVector<MessageRecord> result;
    if (!QFile::exists(path)) return result;

    const QJsonObject obj = SealedFiles::readJson(path);
    if (!obj.contains("cipher")) return result;

    QByteArray plain = SealedFiles::open(masterKey, obj);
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
            reactions,
            m["src"].toObject()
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

    markDirty(path);
}

void DmHistoryStore::replaceAll(const QString& ownAccountId, const QString& peerUserId,
                                const QByteArray& masterKey, const QVector<MessageRecord>& records)
{
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return;

    // In memory first, then the file through the same atomic write as any other change: never removed before.
    load(ownAccountId, peerUserId, masterKey);
    Open& open = opened()[path];
    open.records = records;
    open.ids.clear();
    open.chars = 0;
    for (MessageRecord& record : open.records) {
        if (record.arrivedAtMs == 0) record.arrivedAtMs = QDateTime::currentMSecsSinceEpoch();
        if (record.event.isEmpty() && !record.id.isEmpty()) open.ids.insert(record.id);
        open.chars += record.plaintext.size();
    }
    trimOldest(open);
    markDirty(path);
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
    reader().waitForDone();
    {
        const QMutexLocker locked(&stagedLock());
        stagedReads().remove(path);
    }

    if (auto it = opened().find(path); it != opened().end()) {
        wipeOpen(*it);
        opened().erase(it);
    }
    SealedFiles::removeFile(path);
}

void DmHistoryStore::flushWrites() {
    if (onGuiThread()) {
        writeTimer()->stop();
        handOverDirty();
    }
    writer().waitForDone();
}

void DmHistoryStore::whenDurable(QObject* context, std::function<void(bool ok)> done) {
    if (!context || !done) return;

    if (onGuiThread()) {
        writeTimer()->stop();
        handOverDirty();
    }

    // Behind everything handed over so far: the writer thread runs it in order.
    writer().start([context = QPointer<QObject>(context), done = std::move(done)]() mutable {
        const bool ok = !g_writeFailed.exchange(false);
        if (!context) return;
        QMetaObject::invokeMethod(context.data(), [done = std::move(done), ok] { done(ok); }, Qt::QueuedConnection);
    });
}

void DmHistoryStore::replaceKey(const QByteArray& oldKey, const QByteArray& newKey) {
    if (oldKey.isEmpty() || newKey.isEmpty()) return;
    const QByteArray oldTag = keyTagOf(oldKey);

    for (Open& open : opened()) {
        if (open.keyTag != oldTag) continue;
        wipeOpen(open);
        open.masterKey = QByteArray(newKey.constData(), newKey.size());
        open.keyTag = keyTagOf(newKey);
    }

    {
        const QMutexLocker locked(&pendingLock());
        for (Pending& pending : pendingWrites()) {
            if (pending.masterKey != oldKey) continue;
            sodium_memzero(pending.masterKey.data(), static_cast<size_t>(pending.masterKey.size()));
            pending.masterKey = QByteArray(newKey.constData(), newKey.size());
        }
    }

    // Read ahead under the old key: read again when wanted.
    {
        const QMutexLocker locked(&stagedLock());
        for (auto it = stagedReads().begin(); it != stagedReads().end();) {
            if (it->keyTag == oldTag) it = stagedReads().erase(it);
            else ++it;
        }
    }

    DmSessionStore::replaceKey(oldKey, newKey);
}

void DmHistoryStore::closeAll() {
    // Written out, then the plaintext dropped from memory. Dropped, not
    // wiped: the strings are shared with what the views held, and wiping a
    // copy made to wipe it would only double the memory for nothing.
    flushWrites();
    reader().waitForDone();
    {
        const QMutexLocker locked(&stagedLock());
        stagedReads().clear();
    }

    for (Open& open : opened()) wipeOpen(open);
    opened().clear();

    // The ratchet states are kept the same way and go the same way: one call, for every place that closes the stores.
    DmSessionStore::closeAll();
}

void DmHistoryStore::keepOpen(const QString& path, const QByteArray& masterKey, const QVector<MessageRecord>& records) {
    if (!opened().contains(path) && opened().size() >= kMaxOpen) {
        // One waiting to be written is not let go: it is written first.
        auto oldest = opened().end();
        for (auto it = opened().begin(); it != opened().end(); ++it)
            if (!it->dirty && (oldest == opened().end() || it->used < oldest->used)) oldest = it;
        if (oldest == opened().end()) {
            flushWrites();
            oldest = opened().begin();
            for (auto it = opened().begin(); it != opened().end(); ++it)
                if (it->used < oldest->used) oldest = it;
        }
        wipeOpen(*oldest);
        opened().erase(oldest);
    }

    Open& open = opened()[path];
    wipeOpen(open);
    open.keyTag = keyTagOf(masterKey);
    open.masterKey = QByteArray(masterKey.constData(), masterKey.size());
    open.dirty = false;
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
    // Changed in the open conversation itself, not in a copy of all of it.
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return false;
    load(ownAccountId, peerUserId, masterKey);
    Open& open = opened()[path];

    for (auto& m : open.records) {
        if (!isMessage(m, authorUserId, id)) continue;

        open.chars += newPlaintext.size() - m.plaintext.size();
        m.plaintext = newPlaintext;
        m.edited = true;
        trimOldest(open);
        markDirty(path);
        return true;
    }

    return false;
}

bool DmHistoryStore::setPinned(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                               const QString& id, qint64 pinnedAtMs, const QString& pinnedBy)
{
    if (id.isEmpty()) return false;

    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return false;
    load(ownAccountId, peerUserId, masterKey);
    Open& open = opened()[path];

    for (auto& m : open.records) {
        if (!m.event.isEmpty() || m.id != id) continue;
        if ((m.pinnedAtMs != 0) == (pinnedAtMs != 0)) return false;
        m.pinnedAtMs = pinnedAtMs;
        m.pinnedBy = pinnedAtMs != 0 ? pinnedBy : QString();
        markDirty(path);
        return true;
    }

    return false;
}

bool DmHistoryStore::setReaction(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                                 const QString& id, const QString& key, quint64 user, bool on, int maxKinds, bool* found)
{
    if (found) *found = false;
    if (id.isEmpty() || key.isEmpty() || user == 0) return false;

    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return false;
    load(ownAccountId, peerUserId, masterKey);
    Open& open = opened()[path];

    for (auto& m : open.records) {
        if (!m.event.isEmpty() || m.id != id) continue;
        if (found) *found = true;
        synapsys::model::Message probe;
        probe.setReactions(m.reactions);
        const bool known = std::any_of(m.reactions.cbegin(), m.reactions.cend(),
                                       [&key](const synapsys::model::Reaction& r) { return r.key == key; });
        if (on && !known && m.reactions.size() >= maxKinds) return false;
        if (!probe.setReaction(key, user, on)) return false;
        m.reactions = probe.reactions();
        markDirty(path);
        return true;
    }

    return false;
}

bool DmHistoryStore::deleteMessageRecord(const QString& ownAccountId, const QString& peerUserId,
                                 const QByteArray& masterKey, const QString& authorUserId,
                                 const QString& id)
{
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) return false;
    load(ownAccountId, peerUserId, masterKey);
    Open& open = opened()[path];

    bool removed = false;
    for (qsizetype i = 0; i < open.records.size(); ++i) {
        const MessageRecord& m = open.records.at(i);
        if (!isMessage(m, authorUserId, id)) continue;

        // Every record under that id and author goes, as it always has.
        open.chars -= m.plaintext.size();
        open.ids.remove(m.id);
        open.records.removeAt(i);
        --i;
        removed = true;
    }

    if (removed) markDirty(path);
    return removed;
}

// --- Persistence and paths ---

QTimer* DmHistoryStore::writeTimer() {
    static QTimer* timer = [] {
        auto* t = new QTimer();
        t->setSingleShot(true);
        t->setInterval(kWriteDelayMs);
        QObject::connect(t, &QTimer::timeout, t, [] { handOverDirty(); });

        return t;
    }();
    return timer;
}

void DmHistoryStore::markDirty(const QString& path) {
    auto it = opened().find(path);
    if (it == opened().end()) return;
    it->dirty = true;

    // A burst of changes is one write, a moment after the first. Without an
    // event loop to wait on, written at once.
    if (!onGuiThread()) {
        handOverDirty();
        return;
    }
    if (!writeTimer()->isActive()) writeTimer()->start();
}

void DmHistoryStore::handOverDirty() {
    for (auto it = opened().begin(); it != opened().end(); ++it) {
        if (!it->dirty) continue;
        it->dirty = false;
        scheduleWrite(it.key(), it->masterKey, it->records);
    }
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
            g_writeFailed = true;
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
        if (!m.source.isEmpty()) o["src"] = m.source;
        arr.push_back(o);
    }

    QByteArray plain = QJsonDocument(arr).toJson(QJsonDocument::Compact);

    const QJsonObject obj = SealedFiles::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    SealedFiles::writeJsonAtomically(path, obj);
}

QString DmHistoryStore::pathFor(const QString& ownAccountId, const QString& peerUserId) {
    // Personal notebooks keep files of their own name: nothing that clears an account's messages reaches them.
    // Their owner is no account (isAccountId refuses it, so no server can hand it out): the path is made here.
    if (ownAccountId == QLatin1String(PersonalNotes::kNotesOwner)) {
        if (!AccountFiles::isPeerId(peerUserId)) return QString();
        return AccountFiles::dataDir() + QStringLiteral("/notes_") + ownAccountId + QLatin1Char('_') + peerUserId + QStringLiteral(".json");
    }
    return AccountFiles::accountFile(QStringLiteral("dm_history_"), ownAccountId, peerUserId);
}

} // namespace synapsys::network
