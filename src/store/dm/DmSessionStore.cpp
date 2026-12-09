#include "DmSessionStore.h"

#include <QDateTime>

#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"

#include <QDir>
#include <sodium.h>

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPair>
#include <QPointer>
#include <QRegularExpression>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <algorithm>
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

        // The receive-only alternate of a collision, while it is kept.
        if (session.alternate.isValid()) {
            crypto::DmRatchet::State alternate = session.alternate;
            crypto::DmRatchet::expireSkipped(alternate, QDateTime::currentMSecsSinceEpoch());
            plainObj["alternate"] = crypto::DmRatchet::toJson(alternate);
            plainObj["alternateOpenedAtMs"] = QString::number(session.alternateOpenedAtMs);
        }
        QByteArray plain = QJsonDocument(plainObj).toJson(QJsonDocument::Compact);

        QJsonObject obj = SealedFiles::seal(masterKey, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

        obj["v"] = DmSessionStore::kFormatVersion;

        SealedFiles::writeJsonAtomically(path, obj);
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

bool DmSessionStore::exists(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId) {
    const QString path = pathFor(ownAccountId, peerUserId, deviceId);
    return !path.isEmpty() && QFile::exists(path);
}

bool DmSessionStore::existsAny(const QString& ownAccountId, const QString& peerUserId) {
    return !devices(ownAccountId, peerUserId).isEmpty();
}

DmSessionStore::Session DmSessionStore::load(const QString& ownAccountId, const QString& peerUserId,
                                             const QString& deviceId, const QByteArray& masterKey) {
    const QString path = pathFor(ownAccountId, peerUserId, deviceId);
    if (path.isEmpty() || !QFile::exists(path)) {
        // Gone from disk (ended, erased): not kept in memory either.
        if (auto it = opened().find(path); onGuiThread() && !path.isEmpty() && it != opened().end()) {
            wipeOpen(*it);
            opened().erase(it);
        }
        throw std::runtime_error("No DM session found for this device");
    }

    // Open already, with this key: no read, no unsealing, no parsing.
    if (onGuiThread()) {
        if (auto it = opened().constFind(path); it != opened().constEnd() && it->keyTag == keyTagOf(masterKey)) {
            Session s = it->session;
            crypto::DmRatchet::expireSkipped(s.ratchet, QDateTime::currentMSecsSinceEpoch());
            return s;
        }

        // What waits to be written to it is there first.
        flush();
    }
    writer().waitForDone();

    const QJsonObject obj = SealedFiles::readJson(path);
    if (obj.value("v").toInt() < kFormatVersion)
        throw std::runtime_error("DM session file is from before linked devices");
    if (obj.value("v").toInt() > kFormatVersion) throw SealedFiles::NewerFormat();

    QByteArray plain = SealedFiles::open(masterKey, obj);
    QJsonObject plainObj = QJsonDocument::fromJson(plain).object();
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    Session s;
    s.ratchet = crypto::DmRatchet::fromJson(plainObj["ratchet"].toObject());

    if (!s.ratchet.isValid())
        throw std::runtime_error("DM session file holds no usable ratchet state");

    if (plainObj.contains("alternate")) {
        s.alternate = crypto::DmRatchet::fromJson(plainObj["alternate"].toObject());
        s.alternateOpenedAtMs = plainObj["alternateOpenedAtMs"].toString().toLongLong();
        if (!s.alternate.isValid()) s.alternate = crypto::DmRatchet::State();
    }

    // Skipped keys past their lifetime go here too, not only when a message
    // comes: a quiet conversation would otherwise keep them for good.
    crypto::DmRatchet::expireSkipped(s.ratchet, QDateTime::currentMSecsSinceEpoch());

    if (onGuiThread()) keepOpen(path, masterKey, s);
    return s;
}

DmSessionStore::Opened DmSessionStore::receive(Session& session, const crypto::DmRatchet::Header& header,
                                               const std::function<bool(const QByteArray& messageKey)>& open, qint64 nowMs) {
    // An alternate past its time goes before anything is tried with it.
    if (session.alternate.isValid() && session.alternateOpenedAtMs > 0
        && nowMs - session.alternateOpenedAtMs >= kAlternateLifetimeMs) {
        session.alternate = crypto::DmRatchet::State();
        session.alternateOpenedAtMs = 0;
    }

    // On a copy: a key that does not open the message leaves the ratchet as it was.
    const auto attempt = [&header, &open](crypto::DmRatchet::State& state) {
        crypto::DmRatchet::State trial = state;
        try {
            QByteArray key = crypto::DmRatchet::receivingKey(trial, header);
            const bool ok = open(key);
            sodium_memzero(key.data(), static_cast<size_t>(key.size()));
            if (!ok) return false;
        } catch (const std::exception&) {
            return false;
        }
        crypto::DmRatchet::consumeSkipped(trial, header);
        state = trial;
        return true;
    };

    const QByteArray heardBefore = session.ratchet.receivePublicKey;
    if (attempt(session.ratchet)) {
        // A new ratchet key on the active session: the other side answers there now.
        if (session.alternate.isValid() && session.ratchet.receivePublicKey != heardBefore) {
            session.alternate = crypto::DmRatchet::State();
            session.alternateOpenedAtMs = 0;
        }
        return Opened::Active;
    }

    if (session.alternate.isValid() && attempt(session.alternate)) {
        if (session.alternateOpenedAtMs == 0) session.alternateOpenedAtMs = nowMs;
        return Opened::Alternate;
    }
    return Opened::None;
}

void DmSessionStore::store(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId,
                           const QByteArray& masterKey, const crypto::DmRatchet::State& ratchet)
{
    Session s;
    s.ratchet = ratchet;
    store(ownAccountId, peerUserId, deviceId, masterKey, s);
}

void DmSessionStore::store(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId,
                           const QByteArray& masterKey, const Session& session)
{
    const QString path = pathFor(ownAccountId, peerUserId, deviceId);
    if (path.isEmpty()) throw std::runtime_error("DM session named by a malformed id");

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

void DmSessionStore::storeLater(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId,
                                const QByteArray& masterKey, const Session& session)
{
    const QString path = pathFor(ownAccountId, peerUserId, deviceId);

    // Only a session already open here, whose file exists, is written
    // later; anything else is written now.
    auto it = opened().find(path);
    if (path.isEmpty() || !onGuiThread() || it == opened().end() || it->keyTag != keyTagOf(masterKey)
        || !QFile::exists(path)) {
        store(ownAccountId, peerUserId, deviceId, masterKey, session);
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

void DmSessionStore::remove(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId) {
    const QString path = pathFor(ownAccountId, peerUserId, deviceId);
    if (path.isEmpty()) return;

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
    SealedFiles::removeFile(path);
}

void DmSessionStore::removeAll(const QString& ownAccountId, const QString& peerUserId) {
    for (const QString& device : devices(ownAccountId, peerUserId))
        remove(ownAccountId, peerUserId, device);
    removePendingFirst(ownAccountId, peerUserId);
}

// --- Requests waiting for a first message ---

namespace {
    QString pendingFirstPath(const QString& ownAccountId, const QString& peerUserId) {
        return AccountFiles::accountFile(QStringLiteral("dm_first_"), ownAccountId, peerUserId);
    }
}

void DmSessionStore::storePendingFirst(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                                       const QList<FirstPart>& parts, bool sent, bool quiet) {
    const QString path = pendingFirstPath(ownAccountId, peerUserId);
    if (path.isEmpty()) throw std::runtime_error("pending first message named by a malformed id");

    QJsonArray list;
    for (const FirstPart& p : parts) {
        QJsonObject o{ { "device", p.deviceId }, { "eph", QString::fromLatin1(p.ephemeralPublicKey.toBase64()) },
                       { "spk", QString::number(p.spkKeyId) } };
        if (p.hasOpk) o["opk"] = QString::number(p.opkKeyId);
        list.append(o);
    }
    QJsonObject root{ { "parts", list } };
    if (sent) root["sent"] = true;
    if (quiet) root["quiet"] = true;
    QByteArray plain = QJsonDocument(root).toJson(QJsonDocument::Compact);
    QJsonObject obj = SealedFiles::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
    obj["v"] = 1;
    SealedFiles::writeJsonAtomically(path, obj);
}

QList<DmSessionStore::FirstPart> DmSessionStore::loadPendingFirst(const QString& ownAccountId, const QString& peerUserId,
                                                                  const QByteArray& masterKey, bool* sent, bool* quiet) {
    QList<FirstPart> out;
    if (sent) *sent = false;
    if (quiet) *quiet = false;
    const QString path = pendingFirstPath(ownAccountId, peerUserId);
    if (path.isEmpty() || !QFile::exists(path)) return out;
    try {
        const QJsonObject envelope = SealedFiles::readJson(path);
        QByteArray plain = SealedFiles::open(masterKey, envelope);
        const QJsonObject root = QJsonDocument::fromJson(plain).object();
        const QJsonArray parts = root.value("parts").toArray();
        if (sent) *sent = root.value("sent").toBool(false);
        if (quiet) *quiet = root.value("quiet").toBool(false);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

        // Only what is shaped right, a list's worth at most.
        for (const QJsonValue& v : parts) {
            if (out.size() >= 2 * 5) break;
            const QJsonObject o = v.toObject();
            FirstPart p;
            p.deviceId = o.value("device").toString();
            p.ephemeralPublicKey = QByteArray::fromBase64(o.value("eph").toString().toLatin1());
            p.spkKeyId = o.value("spk").toString().toLongLong();
            p.hasOpk = o.contains("opk");
            p.opkKeyId = o.value("opk").toString().toLongLong();
            if (!model::ids::isDeviceId(p.deviceId) || p.ephemeralPublicKey.size() != 32 || p.spkKeyId <= 0
                || (p.hasOpk && p.opkKeyId <= 0))
                continue;
            out << p;
        }
    } catch (const std::exception& e) {
        qWarning() << "DmSessionStore: the requests waiting for a first message do not open:" << e.what();
        out.clear();
    }
    return out;
}

bool DmSessionStore::pendingFirstExists(const QString& ownAccountId, const QString& peerUserId) {
    const QString path = pendingFirstPath(ownAccountId, peerUserId);
    return !path.isEmpty() && QFile::exists(path);
}

void DmSessionStore::removePendingFirst(const QString& ownAccountId, const QString& peerUserId) {
    const QString path = pendingFirstPath(ownAccountId, peerUserId);
    if (!path.isEmpty() && QFile::exists(path)) SealedFiles::removeFile(path);
}

// --- Paths ---

namespace {
    /** @brief "<peer>_<device>" out of a session file's name; false for anything else (a pre-54 file among them). */
    bool splitSessionName(const QString& rest, QString& peer, QString& device) {
        static const QRegularExpression shape(QStringLiteral("\\A([0-9]{1,20}|r[0-9a-f]{32}-[0-9]{1,20})_([0-9a-f]{32})\\z"));
        const QRegularExpressionMatch m = shape.match(rest);
        if (!m.hasMatch()) return false;
        peer = m.captured(1);
        device = m.captured(2);
        return true;
    }

    /** @brief Every (peer, device) with a session file of the account. */
    QList<QPair<QString, QString>> sessionFiles(const QString& ownAccountId, const QString& onlyPeer) {
        QList<QPair<QString, QString>> out;
        if (!AccountFiles::isAccountId(ownAccountId)) return out;
        if (!onlyPeer.isNull() && !AccountFiles::isPeerId(onlyPeer)) return out;

        const QString prefix = QStringLiteral("dm_session_") + ownAccountId + QLatin1Char('_')
                             + (onlyPeer.isNull() ? QString() : onlyPeer + QLatin1Char('_'));
        const QString base = QStringLiteral("dm_session_") + ownAccountId + QLatin1Char('_');
        const QDir dir(AccountFiles::dataDir());

        for (const QString& name : dir.entryList({ prefix + QStringLiteral("*.json") }, QDir::Files, QDir::Name)) {
            QString peer, device;
            if (!splitSessionName(name.mid(base.size(), name.size() - base.size() - 5), peer, device)) continue;
            if (!onlyPeer.isNull() && peer != onlyPeer) continue;
            out.append({ peer, device });
        }
        return out;
    }
}

QStringList DmSessionStore::peers(const QString& ownAccountId) {
    QStringList out;
    for (const auto& [peer, device] : sessionFiles(ownAccountId, QString()))
        if (!out.contains(peer)) out << peer;
    return out;
}

QStringList DmSessionStore::devices(const QString& ownAccountId, const QString& peerUserId) {
    QStringList out;
    if (peerUserId.isEmpty()) return out;
    for (const auto& [peer, device] : sessionFiles(ownAccountId, peerUserId)) out << device;
    std::sort(out.begin(), out.end());
    return out;
}

QString DmSessionStore::pathFor(const QString& ownAccountId, const QString& peerUserId, const QString& deviceId) {
    return AccountFiles::deviceFile(QStringLiteral("dm_session_"), ownAccountId, peerUserId, deviceId);
}

} // namespace synapsys::network
