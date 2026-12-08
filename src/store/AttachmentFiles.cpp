#include "AttachmentFiles.h"

#include "src/network/AttachmentTransfer.h"
#include "src/platform/AppPaths.h"
#include "src/crypto/FileCrypto.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSaveFile>
#include <QtConcurrent>

#include <algorithm>

#include <sodium.h>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifdef Q_OS_MACOS
#include <sys/xattr.h>
#endif

namespace synapsys::utils {

void AttachmentFiles::markFromInternet(const QString& path) {
#if defined(Q_OS_WIN)
    const std::wstring stream = QDir::toNativeSeparators(path + QStringLiteral(":Zone.Identifier")).toStdWString();
    HANDLE h = CreateFileW(stream.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;

    static const char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    DWORD written = 0;
    WriteFile(h, zone, DWORD(sizeof(zone) - 1), &written, nullptr);
    CloseHandle(h);
#elif defined(Q_OS_MACOS)
    // The quarantine flag a browser sets: Gatekeeper asks before anything in
    // it runs. "0081" is "downloaded, not yet approved".
    const QByteArray value = QStringLiteral("0081;%1;SynapSYS;")
        .arg(QDateTime::currentSecsSinceEpoch(), 8, 16, QLatin1Char('0')).toLatin1();
    const QByteArray file = QFile::encodeName(path);
    setxattr(file.constData(), "com.apple.quarantine", value.constData(), static_cast<size_t>(value.size()), 0, 0);
#else
    Q_UNUSED(path)
#endif
}

namespace {

    /** @brief Disk budget for channel files; DM files are not counted, they are not a cache. */
    constexpr qint64 kCacheBytes = 1024ll * 1024 * 1024;

    /** @brief Files this recent are never pruned: one may be playing, or about to be saved. */
    constexpr qint64 kPruneGraceSecs = 10 * 60;

    QString root() { return appDataDir() + QStringLiteral("/attachments/"); }

    QString ephemeralDir() { return root() + QStringLiteral("ephemeral"); }

    QString outgoingDir() { return root() + QStringLiteral("outgoing"); }

    /** @brief Most tokens with different keys waited on for one id; more is someone trying keys. */
    constexpr int kMaxWaitingPerId = 4;

    /** @brief Whether a sealed file on disk has the size its message says and its ends open under its key. */
    bool verify(const QString& path, const MessageMarkup::FileAttachment& f) {
        if (crypto::FileCrypto::plainSize(QFileInfo(path).size()) != f.bytes) return false;
        crypto::SealedFileReader reader(path, f.key);
        return reader.open(QIODevice::ReadOnly);
    }

    /** @brief Takes whatever is written and keeps none of it, for checking a file by opening it. */
    class Discard : public QIODevice {
    protected:
        qint64 readData(char*, qint64) override { return -1; }
        qint64 writeData(const char*, qint64 size) override { return size; }
    };

    /**
     * @brief Whether a sealed file is the one its message describes, every segment of it.
     *
     * What a download is checked with before it is kept and the server's copy
     * released: a file with a good first and last segment and garbage between
     * would otherwise only be found out when it was saved, too late to fetch.
     */
    bool verifyWhole(const QString& path, const MessageMarkup::FileAttachment& f) {
        if (!verify(path, f)) return false;

        QFile in(path);
        Discard sink;
        if (!in.open(QIODevice::ReadOnly) || !sink.open(QIODevice::WriteOnly)) return false;
        return crypto::FileCrypto::open(in, sink, f.key);
    }
}

AttachmentFiles& AttachmentFiles::instance() {
    static AttachmentFiles files;
    return files;
}

AttachmentFiles::AttachmentFiles() {
    // Left from a session that ended without logging out: what is in them is
    // sealed under keys that went with it.
    QDir(ephemeralDir()).removeRecursively();
    QDir(outgoingDir()).removeRecursively();
}

void AttachmentFiles::setTransfer(network::AttachmentTransfer* transfer) {
    if (transfer_ == transfer) return;
    if (transfer_) disconnect(transfer_, nullptr, this, nullptr);
    transfer_ = transfer;
    if (!transfer_) return;

    connect(transfer_, &network::AttachmentTransfer::fetchSaved, this, &AttachmentFiles::onSaved);
    connect(transfer_, &network::AttachmentTransfer::fetchFailed, this, &AttachmentFiles::onFailed);
    connect(transfer_, &network::AttachmentTransfer::fetchProgress, this, &AttachmentFiles::onProgress);
}

void AttachmentFiles::setDmAccount(const QString& accountId) {
    if (accountId != dmAccount_) dmDiskBytes_ = -1;
    dmAccount_ = accountId;
}

bool AttachmentFiles::mayCollectDm(qint64 bytes) {
    if (dmAccount_.isEmpty() || bytes < 0 || bytes > kAutoCollectMaxBytes) return false;

    // Counted from the folder, then kept up as files are asked for; counted
    // afresh after a fetch failed or files went (recountDm()), so what never
    // arrived does not use the budget up.
    if (dmDiskBytes_ < 0) {
        dmDiskBytes_ = 0;
        QDirIterator it(root() + QStringLiteral("dm/") + dmAccount_, QDir::Files);
        while (it.hasNext()) {
            it.next();
            dmDiskBytes_ += it.fileInfo().size();
        }
    }

    if (dmDiskBytes_ + bytes > kAutoCollectBudget) return false;
    dmDiskBytes_ += bytes;
    return true;
}

QString AttachmentFiles::outgoingPath() {
    unsigned char raw[16];
    randombytes_buf(raw, sizeof(raw));
    makePrivateDir(outgoingDir());
    return outgoingDir() + QLatin1Char('/')
         + QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(raw), sizeof(raw)).toHex());
}

qint64 AttachmentFiles::maxBlobBytes(qint64 fileBytes) {
    return crypto::FileCrypto::sealedSize(fileBytes);
}

QString AttachmentFiles::pathFor(const QString& id, bool dm) const {
    if (noteIds_.contains(id)) return noteFilesDir() + QLatin1Char('/') + id;
    if (!dm) return root() + QStringLiteral("files/") + id;
    if (ephemeralIds_.contains(id)) return ephemeralDir() + QLatin1Char('/') + id;
    return dmAccount_.isEmpty() ? QString() : root() + QStringLiteral("dm/") + dmAccount_ + QLatin1Char('/') + id;
}

QString AttachmentFiles::existing(const QString& id, bool dm) const {
    // A DM file that was once seen as a channel one, or the other way round,
    // is still the same sealed blob; either place will do.
    for (const QString& p : { pathFor(id, dm), pathFor(id, !dm) })
        if (!p.isEmpty() && QFileInfo::exists(p)) return p;
    return {};
}

QString AttachmentFiles::slotOf(const File& f) {
    return f.id + QLatin1Char('#') + QString::fromLatin1(f.key.toHex());
}

bool AttachmentFiles::foreignKey(const File& f) const {
    const auto it = verifiedKey_.constFind(f.id);
    return it != verifiedKey_.constEnd() && *it != f.key;
}

AttachmentFiles::Status AttachmentFiles::statusFor(const File& f, bool dm) {
    if (dm) dmIds_.insert(f.id);

    // Another key already opened this id: this token is not that file.
    if (foreignKey(f)) {
        Status s;
        s.state = State::Failed;
        return s;
    }

    const QString slot = slotOf(f);
    auto it = status_.find(slot);
    if (it != status_.end()) return *it;

    Status s;
    if (failed_.contains(slot)) {
        s.state = State::Failed;
    } else if (const QString path = existing(f.id, dm); !path.isEmpty()) {
        // Kept by an earlier session under some key; it is this token's file
        // only if it opens under this token's. Left alone if not.
        if (verifiedKey_.value(f.id) == f.key || verify(path, f)) {
            verifiedKey_.insert(f.id, f.key);
            s.state = State::Ready;
        } else {
            s.state = State::Failed;
            failed_.insert(slot, true);
        }
    }

    // Remembered, so drawing the card again does not ask the disk again.
    status_.insert(slot, s);
    return s;
}

void AttachmentFiles::setServerMaxBytes(qint64 bytes) {
    serverMaxBytes_ = bytes;
}

void AttachmentFiles::fetch(const File& f, bool dm) {
    const Status s = statusFor(f, dm);
    if (s.state == State::Ready || s.state == State::Loading || foreignKey(f)) return;

    const QString slot = slotOf(f);
    Status& st = status_[slot];
    const QString path = pathFor(f.id, dm);

    // The download is held to the size the message claims, so the claim is
    // held to what could have been sent: no more than the server takes, and
    // never more than the client fetches from anyone. Asking again will not
    // make it smaller. A hub's file was taken under its host's cap (a moved
    // one under a former host's), not this server's.
    const bool hubFile = transfer_ && transfer_->isHubFile(f.id);
    const qint64 limit = serverMaxBytes_ > 0 && !hubFile ? std::min(serverMaxBytes_, kHardMaxBytes) : kHardMaxBytes;
    if (f.bytes < 0 || f.bytes > limit) {
        st.state = State::Failed;
        failed_.insert(slot, true);
        emit changed(f.id);
        return;
    }

    // One download per id, whichever tokens wait for it; a few keys at most.
    // An id being fetched as a picture (one message naming it both ways) is
    // not this card's to wait for: that answer goes to the picture.
    // A note's is here or nowhere: no server has it.
    if (noteIds_.contains(f.id)) {
        st.state = State::Failed;
        failed_.insert(slot, true);
        emit changed(f.id);
        return;
    }

    const bool underway = waiting_.contains(f.id);
    const bool clash = !underway && transfer_ && transfer_->isFetching(f.id);
    if (!transfer_ || path.isEmpty() || clash || waiting_.count(f.id) >= kMaxWaitingPerId) {
        st.state = State::Failed;
        // For want of a connection it may come right; past the keys tried, it will not.
        failed_.insert(slot, transfer_ && !path.isEmpty());
        emit changed(f.id);
        return;
    }

    failed_.remove(slot);
    st.state = State::Loading;
    st.received = 0;
    st.total = maxBlobBytes(f.bytes);
    waiting_.insert(f.id, f);

    if (!underway) transfer_->fetchToFile(f.id, path + QStringLiteral(".part"), maxBlobBytes(f.bytes));
    emit changed(f.id);
}

void AttachmentFiles::collect(const File& f, bool persist) {
    if (f.id.isEmpty() || foreignKey(f)) return;
    dmIds_.insert(f.id);
    if (!persist) ephemeralIds_.insert(f.id);

    // Unasked only within a budget: the server frees a DM file once it is
    // fetched, so a peer could otherwise fill this disk at the upload limit.
    // A large one, or one past the budget, waits on the server for a click.
    if (!mayCollectDm(f.bytes)) return;
    fetch(f, true);
}

void AttachmentFiles::addOwn(const File& f, const QString& sealedPath, bool dm, bool persist) {
    // An id the server handed out that is already another file's here: that
    // one stays. It may be the only copy (the server lets a DM file go once
    // fetched), and the server is not to replace it by naming it again.
    const bool taken = foreignKey(f) || QFile::exists(existing(f.id, dm));
    if (taken) {
        QFile::remove(sealedPath);
        return;
    }

    if (dm) dmIds_.insert(f.id);
    if (dm && !persist) ephemeralIds_.insert(f.id);

    const QString path = pathFor(f.id, dm);
    if (path.isEmpty()) {
        QFile::remove(sealedPath);
        return;
    }

    makePrivateDir(QFileInfo(path).absolutePath());
    if (!QFile::rename(sealedPath, path)) {
        QFile::remove(sealedPath);
        return;
    }

    makePrivateFile(path);
    verifiedKey_.insert(f.id, f.key);
    Status& s = status_[slotOf(f)];
    s.state = State::Ready;
    emit changed(f.id);
}

void AttachmentFiles::onProgress(const QString& id, qint64 received, qint64 total) {
    bool any = false;
    for (const File& f : waiting_.values(id)) {
        auto it = status_.find(slotOf(f));
        if (it == status_.end() || it->state != State::Loading) continue;
        it->received = received;
        it->total = total;
        any = true;
    }

    if (any) emit changed(id);
}

void AttachmentFiles::onSaved(const QString& id, const QString& partPath) {
    // Every token that waited for this id, in the order they asked; at most
    // one key opens what came.
    const QList<File> waiting = waiting_.values(id);
    if (waiting.isEmpty()) return;   // Another's fetch, to a file of its own.
    waiting_.remove(id);

    QList<File> candidates;
    for (const File& f : waiting) {
        auto it = status_.find(slotOf(f));
        if (it != status_.end() && it->state == State::Loading && !foreignKey(f)) candidates << f;
    }

    if (candidates.isEmpty()) {
        QFile::remove(partPath);
        return;
    }

    const bool dm = dmIds_.contains(id);
    QString finalPath = partPath;
    finalPath.chop(5);   // ".part"

    auto* watcher = new QFutureWatcher<int>(this);
    connect(watcher, &QFutureWatcher<int>::finished, this, [this, watcher, candidates, dm, finalPath]() {
        const int opened = watcher->result();
        watcher->deleteLater();
        const QString id = candidates.first().id;

        // The server's copy of a DM file goes once this client has it whole.
        // Not because a token's key failed: the server's may be the only copy.
        if (opened >= 0 && dm && transfer_) transfer_->release(id);
        if (opened >= 0) {
            verifiedKey_.insert(id, candidates[opened].key);
            synapsys::utils::makePrivateFile(finalPath);
        }

        for (int i = 0; i < candidates.size(); ++i) {
            const File& f = candidates[i];
            const QString slot = slotOf(f);
            Status& s = status_[slot];

            if (i == opened) {
                s.state = State::Ready;
                if (!dm && ++writesSincePrune_ >= 10) pruneCache();
                if (pendingSaves_.contains(slot)) {
                    const QString to = pendingSaves_.take(slot);
                    decryptTo(f, existing(f.id, dm), to);
                }
            } else {
                s.state = State::Failed;
                failed_.insert(slot, true);
                if (pendingSaves_.remove(slot)) emit saveFailed(f.id);
            }
        }

        emit changed(id);
    });
    watcher->setFuture(QtConcurrent::run([partPath, finalPath, candidates]() {
        // Kept only if it is the file its message describes: whole, and every
        // segment of it opening under its key, not only the first and last.
        for (int i = 0; i < candidates.size(); ++i) {
            if (!verifyWhole(partPath, candidates[i])) continue;
            QFile::remove(finalPath);
            return QFile::rename(partPath, finalPath) ? i : -1;
        }

        QFile::remove(partPath);
        return -1;
    }));
}

void AttachmentFiles::onFailed(const QString& id, const QString& error) {
    if (dmIds_.contains(id)) recountDm();
    const QList<File> waiting = waiting_.values(id);
    waiting_.remove(id);

    bool any = false;
    for (const File& f : waiting) {
        const QString slot = slotOf(f);
        auto it = status_.find(slot);
        if (it == status_.end() || it->state != State::Loading) continue;
        it->state = State::Failed;
        // Lost with the connection, or a hub's host away (protocol 66): tried again once it is back.
        failed_.insert(slot, error != QLatin1String("DISCONNECTED") && error != QLatin1String("HOST_OFFLINE"));
        const bool hostAway = error == QLatin1String("HOST_OFFLINE");
        if (hostAway) hostAway_.insert(slot);
        else hostAway_.remove(slot);
        // A save waiting for it: said as the host's absence when that is why (it can be saved later).
        if (pendingSaves_.remove(slot)) {
            if (hostAway) emit saveWaitsForHost(id);
            else emit saveFailed(id);
        }
        any = true;
    }

    if (any) emit changed(id);
}

void AttachmentFiles::saveAs(const File& f, bool dm, const QString& path) {
    const Status s = statusFor(f, dm);
    if (s.state == State::Ready) {
        decryptTo(f, existing(f.id, dm), path);
        return;
    }

    const QString slot = slotOf(f);
    if (foreignKey(f)) {
        emit saveFailed(f.id);
        return;
    }

    pendingSaves_.insert(slot, path);
    if (s.state == State::Failed) {
        // Asked for again: one that failed for want of a connection gets another go.
        if (failed_.value(slot, true)) {
            pendingSaves_.remove(slot);
            emit saveFailed(f.id);
            return;
        }
        failed_.remove(slot);
        hostAway_.remove(slot);
        status_[slot].state = State::Remote;
    }

    fetch(f, dm);

    // Refused at once (larger than it could be): the save waits for nothing.
    if (statusFor(f, dm).state == State::Failed && pendingSaves_.remove(slot)) emit saveFailed(f.id);
}

void AttachmentFiles::decryptTo(const File& f, const QString& sealed, const QString& path) {
    if (sealed.isEmpty()) {
        emit saveFailed(f.id);
        return;
    }

    const QString slot = slotOf(f);
    status_[slot].saving = true;
    emit changed(f.id);

    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, f, slot, path]() {
        const bool ok = watcher->result();
        watcher->deleteLater();

        Status& s = status_[slot];
        s.saving = false;
        if (ok) {
            s.savedPath = path;
            emit saved(f.id, path);
        } else {
            emit saveFailed(f.id);
        }
        emit changed(f.id);
    });
    watcher->setFuture(QtConcurrent::run([sealed, path, key = f.key]() {
        QFile in(sealed);
        if (!in.open(QIODevice::ReadOnly)) return false;

        // All or nothing: a file that does not open to the end is never left
        // behind half-written under the name the user chose.
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly)) return false;
        if (!crypto::FileCrypto::open(in, out, key)) {
            out.cancelWriting();
            return false;
        }
        if (!out.commit()) return false;

        markFromInternet(path);
        return true;
    }));
}

QIODevice* AttachmentFiles::openReader(const File& f, bool dm, QObject* parent) {
    if (foreignKey(f)) return nullptr;
    const QString path = existing(f.id, dm);
    if (path.isEmpty()) return nullptr;

    auto* reader = new crypto::SealedFileReader(path, f.key, parent);
    if (!reader->open(QIODevice::ReadOnly)) {
        delete reader;
        return nullptr;
    }
    return reader;
}

void AttachmentFiles::forget(const QVector<File>& files, bool release) {
    recountDm();
    for (const File& f : files) {
        // Only the copies of the file this message's key opens: a message
        // naming someone else's id cannot take that file away.
        if (foreignKey(f)) continue;

        if (release && transfer_) transfer_->release(f.id);

        // And only one this key is known to open: by now, or by opening it.
        // A token that merely names an id, with a key of its own, deletes
        // nothing that is somebody else's.
        const bool known = verifiedKey_.value(f.id) == f.key;
        for (const QString& p : { pathFor(f.id, true), ephemeralDir() + QLatin1Char('/') + f.id })
            if (!p.isEmpty() && QFile::exists(p) && (known || verify(p, f))) QFile::remove(p);

        const QString slot = slotOf(f);
        status_.remove(slot);
        failed_.remove(slot);
        pendingSaves_.remove(slot);
        verifiedKey_.remove(f.id);
        emit changed(f.id);
    }
}

void AttachmentFiles::clear() {
    verifiedKey_.clear();
    waiting_.clear();
    status_.clear();
    failed_.clear();
    dmIds_.clear();
    noteIds_.clear();
    ephemeralIds_.clear();
    pendingSaves_.clear();
    dmAccount_.clear();
    dmDiskBytes_ = -1;
    QDir(ephemeralDir()).removeRecursively();
}

void AttachmentFiles::retryTransient() {
    for (auto it = failed_.begin(); it != failed_.end();) {
        if (!it.value()) {
            const QString slot = it.key();
            // The slot is the id, '#', then the key in hex, which holds no '#'.
            const QString id = slot.left(slot.lastIndexOf(QLatin1Char('#')));
            it = failed_.erase(it);
            status_.remove(slot);
            hostAway_.remove(slot);
            emit changed(id);
        } else {
            ++it;
        }
    }
}

void AttachmentFiles::pruneCache() {
    writesSincePrune_ = 0;
    const QString dir = root() + QStringLiteral("files");
    (void)QtConcurrent::run([dir]() {
        const QDateTime cutoff = QDateTime::currentDateTimeUtc().addSecs(-kPruneGraceSecs);
        QFileInfoList files = QDir(dir).entryInfoList(QDir::Files, QDir::Time | QDir::Reversed);
        qint64 total = 0;
        for (const QFileInfo& f : files) total += f.size();

        for (const QFileInfo& f : files) {
            if (total <= kCacheBytes) break;
            if (f.lastModified().toUTC() > cutoff) continue;
            total -= f.size();
            QFile::remove(f.absoluteFilePath());
        }
    });
}

}
