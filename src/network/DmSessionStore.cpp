#include "DmSessionStore.h"

#include <QDateTime>

#include "LocalVault.h"

#include <QDir>
#include <sodium.h>

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <stdexcept>

namespace synapsys::network {

namespace {
    /**
     * @brief One conversation's session, as the UI thread last left it.
     *
     * Reading, opening and parsing the file for every message in or out, and
     * sealing and flushing the whole of it again, was the cost of each one,
     * and grew with the keys a conversation had skipped past. Kept here for
     * the login instead; logging out drops it (closeAll()).
     */
    struct Open {
        QByteArray keyTag;                ///< Which master key it was opened with.
        DmSessionStore::Session session;
        QByteArray masterKey;             ///< To seal it with when it is written; wiped when dropped.
        bool dirty = false;               ///< Changed here, not yet handed to the writer.
    };

    QHash<QString, Open>& opened() {
        static QHash<QString, Open> map;
        return map;
    }

    /** @brief A short fingerprint of a master key, so a session opened with another key is never handed out. */
    QByteArray keyTagOf(const QByteArray& masterKey) {
        QByteArray tag(16, 0);
        crypto_generichash(reinterpret_cast<unsigned char*>(tag.data()), static_cast<size_t>(tag.size()),
                           reinterpret_cast<const unsigned char*>(masterKey.constData()),
                           static_cast<unsigned long long>(masterKey.size()), nullptr, 0);
        return tag;
    }

    void wipeOpen(Open& open) {
        if (!open.masterKey.isEmpty()) sodium_memzero(open.masterKey.data(), static_cast<size_t>(open.masterKey.size()));
    }

    /** @brief How long a changed session waits for others before it is written: a burst is one write. */
    constexpr int kWriteDelayMs = 250;

    /** @brief What waits to be written, per file: only the newest state of each. */
    struct Pending {
        QByteArray masterKey;
        DmSessionStore::Session session;
    };

    QMutex& pendingLock() {
        static QMutex lock;
        return lock;
    }

    QHash<QString, Pending>& pendingWrites() {
        static QHash<QString, Pending> map;
        return map;
    }

    /** @brief Set when a write on the writer thread failed; read and cleared by whenDurable(). */
    std::atomic<bool> g_writeFailed{ false };

    /** @brief One thread, so the writes of a file happen in the order they were asked for. */
    QThreadPool& writer() {
        static QThreadPool* pool = [] {
            auto* p = new QThreadPool();
            p->setMaxThreadCount(1);

            // Whatever waits is on disk before the process goes.
            if (QCoreApplication* app = QCoreApplication::instance())
                QObject::connect(app, &QCoreApplication::aboutToQuit, app, [p] {
                    DmSessionStore::flush();
                    p->waitForDone();
                });
            return p;
        }();
        return *pool;
    }

    /** @brief Seals and writes the file itself. */
    void writeFile(const QString& path, const QByteArray& masterKey, const DmSessionStore::Session& session) {
        // Nothing past its lifetime is written back.
        crypto::DmRatchet::State ratchet = session.ratchet;
        crypto::DmRatchet::expireSkipped(ratchet, QDateTime::currentMSecsSinceEpoch());

        QJsonObject plainObj;
        plainObj["ratchet"] = crypto::DmRatchet::toJson(ratchet);
        plainObj["keepOut"] = session.keepOutgoing;
        plainObj["keepIn"]  = session.keepIncoming;
        if (!session.agreedMode.isEmpty()) plainObj["agreed"] = session.agreedMode;
        QByteArray plain = QJsonDocument(plainObj).toJson(QJsonDocument::Compact);

        QJsonObject obj = LocalVault::seal(masterKey, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

        obj["v"] = DmSessionStore::kFormatVersion;

        LocalVault::writeJsonAtomically(path, obj);
    }

    /** @brief Hands the newest state of a file to the writer thread. */
    void scheduleWrite(const QString& path, const QByteArray& masterKey, const DmSessionStore::Session& session) {
        bool scheduled = false;
        {
            const QMutexLocker locked(&pendingLock());
            scheduled = pendingWrites().contains(path);
            pendingWrites().insert(path, Pending{ QByteArray(masterKey.constData(), masterKey.size()), session });
        }
        if (scheduled) return;

        writer().start([path] {
            Pending pending;
            {
                const QMutexLocker locked(&pendingLock());
                if (!pendingWrites().contains(path)) return;
                pending = pendingWrites().take(path);
            }

            // Only ever brings a file up to date: one that has gone meanwhile
            // (the conversation ended, the account was erased) stays gone.
            try {
                if (QFile::exists(path)) writeFile(path, pending.masterKey, pending.session);
            } catch (const std::exception& e) {
                qWarning() << "DM session could not be written:" << e.what();
                g_writeFailed = true;
            }
            sodium_memzero(pending.masterKey.data(), static_cast<size_t>(pending.masterKey.size()));
        });
    }

    /** @brief Hands every changed session to the writer thread. */
    void handOverDirty() {
        for (auto it = opened().begin(); it != opened().end(); ++it) {
            if (!it->dirty) continue;
            it->dirty = false;
            scheduleWrite(it.key(), it->masterKey, it->session);
        }
    }

    /** @brief The timer that does it a moment after the first change; GUI thread only. */
    QTimer* writeTimer() {
        static QTimer* timer = [] {
            auto* t = new QTimer();
            t->setSingleShot(true);
            t->setInterval(kWriteDelayMs);
            QObject::connect(t, &QTimer::timeout, t, [] { handOverDirty(); });
            return t;
        }();
        return timer;
    }

    bool onGuiThread() {
        QCoreApplication* app = QCoreApplication::instance();
        return app && QThread::currentThread() == app->thread();
    }

    /** @brief Remembers a session as open. */
    void keepOpen(const QString& path, const QByteArray& masterKey, const DmSessionStore::Session& session) {
        // Bounded: past this, one that is not waiting to be written is let go and read again when wanted.
        constexpr int kMaxOpen = 256;
        if (!opened().contains(path) && opened().size() >= kMaxOpen) {
            for (auto it = opened().begin(); it != opened().end(); ++it) {
                if (it->dirty) continue;
                wipeOpen(*it);
                opened().erase(it);
                break;
            }
        }

        Open& open = opened()[path];
        wipeOpen(open);
        open.keyTag = keyTagOf(masterKey);
        open.session = session;
        open.masterKey = QByteArray(masterKey.constData(), masterKey.size());
        open.dirty = false;
    }
}

bool DmSessionStore::exists(const QString& ownAccountId, const QString& peerUserId) {
    return QFile::exists(pathFor(ownAccountId, peerUserId));
}

DmSessionStore::Session DmSessionStore::load(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey) {
    const QString path = pathFor(ownAccountId, peerUserId);
    if (!QFile::exists(path)) {
        // Gone from disk (ended, erased): not kept in memory either.
        if (auto it = opened().find(path); it != opened().end()) {
            wipeOpen(*it);
            opened().erase(it);
        }
        throw std::runtime_error("No DM session found for this peer");
    }

    // Open already, with this key: no read, no unsealing, no parsing.
    if (auto it = opened().constFind(path); it != opened().constEnd() && it->keyTag == keyTagOf(masterKey)) {
        Session s = it->session;
        crypto::DmRatchet::expireSkipped(s.ratchet, QDateTime::currentMSecsSinceEpoch());
        return s;
    }

    // What waits to be written to it is there first.
    flush();
    writer().waitForDone();

    const QJsonObject obj = LocalVault::readJson(path);

    QByteArray plain = LocalVault::open(masterKey, obj);
    QJsonObject plainObj = QJsonDocument::fromJson(plain).object();
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    Session s;
    s.ratchet = crypto::DmRatchet::fromJson(plainObj["ratchet"].toObject());
    s.keepOutgoing = plainObj["keepOut"].toBool(true);
    s.keepIncoming = plainObj["keepIn"].toBool(true);
    s.agreedMode   = plainObj["agreed"].toString();

    if (!s.ratchet.isValid())
        throw std::runtime_error("DM session file holds no usable ratchet state");

    // Skipped keys past their lifetime go here too, not only when a message
    // comes: a quiet conversation would otherwise keep them for good.
    crypto::DmRatchet::expireSkipped(s.ratchet, QDateTime::currentMSecsSinceEpoch());

    if (onGuiThread()) keepOpen(path, masterKey, s);
    return s;
}

void DmSessionStore::store(const QString& ownAccountId, const QString& peerUserId,
                   const QByteArray& masterKey,
                   const crypto::DmRatchet::State& ratchet, bool ephemeral)
{
    Session s;
    s.ratchet = ratchet;
    s.keepOutgoing = s.keepIncoming = !ephemeral;
    store(ownAccountId, peerUserId, masterKey, s);
}

void DmSessionStore::store(const QString& ownAccountId, const QString& peerUserId,
                   const QByteArray& masterKey, const Session& session)
{
    const QString path = pathFor(ownAccountId, peerUserId);

    // On disk before this returns, in order after any write still waiting,
    // which is dropped: the one made here is the newer. A failure is the
    // caller's to see.
    {
        const QMutexLocker locked(&pendingLock());
        pendingWrites().remove(path);
    }
    writer().waitForDone();
    writeFile(path, masterKey, session);

    if (onGuiThread()) keepOpen(path, masterKey, session);
}

void DmSessionStore::storeLater(const QString& ownAccountId, const QString& peerUserId,
                                const QByteArray& masterKey, const Session& session)
{
    const QString path = pathFor(ownAccountId, peerUserId);

    // Only a conversation already open here, whose file exists, is written
    // later; anything else is written now.
    auto it = opened().find(path);
    if (!onGuiThread() || it == opened().end() || it->keyTag != keyTagOf(masterKey) || !QFile::exists(path)) {
        store(ownAccountId, peerUserId, masterKey, session);
        return;
    }

    it->session = session;
    it->dirty = true;

    // A burst of messages is one write, a moment after the first.
    if (!writeTimer()->isActive()) writeTimer()->start();
}

void DmSessionStore::flush() {
    if (!onGuiThread()) return;
    writeTimer()->stop();
    handOverDirty();
}

void DmSessionStore::whenDurable(QObject* context, std::function<void(bool ok)> done) {
    if (!context || !done) return;
    flush();

    // Behind everything handed over so far: the writer thread runs it in order.
    writer().start([context = QPointer<QObject>(context), done = std::move(done)]() mutable {
        const bool ok = !g_writeFailed.exchange(false);
        if (!context) return;
        QMetaObject::invokeMethod(context.data(), [done = std::move(done), ok] { done(ok); }, Qt::QueuedConnection);
    });
}

void DmSessionStore::replaceKey(const QByteArray& oldKey, const QByteArray& newKey) {
    if (oldKey.isEmpty() || newKey.isEmpty()) return;
    const QByteArray oldTag = keyTagOf(oldKey);

    for (Open& open : opened()) {
        if (open.keyTag != oldTag) continue;
        wipeOpen(open);
        open.masterKey = QByteArray(newKey.constData(), newKey.size());
        open.keyTag = keyTagOf(newKey);
    }

    const QMutexLocker locked(&pendingLock());
    for (Pending& pending : pendingWrites()) {
        if (pending.masterKey != oldKey) continue;
        sodium_memzero(pending.masterKey.data(), static_cast<size_t>(pending.masterKey.size()));
        pending.masterKey = QByteArray(newKey.constData(), newKey.size());
    }
}

void DmSessionStore::closeAll() {
    // Written out, then dropped from memory, and the key with it.
    flush();
    writer().waitForDone();

    for (Open& open : opened()) wipeOpen(open);
    opened().clear();
}

void DmSessionStore::remove(const QString& ownAccountId, const QString& peerUserId) {
    const QString path = pathFor(ownAccountId, peerUserId);

    // Nothing still waiting may write it back after it is gone.
    {
        const QMutexLocker locked(&pendingLock());
        pendingWrites().remove(path);
    }
    writer().waitForDone();

    if (auto it = opened().find(path); it != opened().end()) {
        wipeOpen(*it);
        opened().erase(it);
    }
    LocalVault::removeFile(path);
}

// --- Paths ---

QStringList DmSessionStore::peers(const QString& ownAccountId) {
    const QString prefix = QStringLiteral("dm_session_") + ownAccountId + QLatin1Char('_');
    QStringList out;
    const QDir dir(LocalVault::dataDir());

    for (const QString& name : dir.entryList({ prefix + QStringLiteral("*.json") }, QDir::Files)) {
        const QString peer = name.mid(prefix.size(), name.size() - prefix.size() - 5);
        if (!peer.isEmpty() && exists(ownAccountId, peer)) out << peer;
    }

    return out;
}

QString DmSessionStore::pathFor(const QString& ownAccountId, const QString& peerUserId) {
    return LocalVault::accountFile(QStringLiteral("dm_session_"), ownAccountId, peerUserId);
}

} // namespace synapsys::network
