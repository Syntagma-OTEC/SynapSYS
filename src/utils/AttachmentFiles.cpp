#include "AttachmentFiles.h"

#include "src/network/AttachmentTransfer.h"
#include "src/utils/AppPaths.h"
#include "src/utils/FileCrypto.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSaveFile>
#include <QtConcurrent>

#include <sodium.h>

namespace synapsys::utils {

namespace {
    /** @brief Disk budget for channel files; DM files are not counted, they are not a cache. */
    constexpr qint64 kCacheBytes = 1024ll * 1024 * 1024;

    /** @brief Files this recent are never pruned: one may be playing, or about to be saved. */
    constexpr qint64 kPruneGraceSecs = 10 * 60;

    QString root() { return appDataDir() + QStringLiteral("/attachments/"); }

    QString ephemeralDir() { return root() + QStringLiteral("ephemeral"); }

    QString outgoingDir() { return root() + QStringLiteral("outgoing"); }

    /** @brief Whether a sealed file on disk is whole and opens under its key. */
    bool verify(const QString& path, const MessageMarkup::FileAttachment& f) {
        if (crypto::FileCrypto::plainSize(QFileInfo(path).size()) != f.bytes) return false;
        crypto::SealedFileReader reader(path, f.key);
        return reader.open(QIODevice::ReadOnly);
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
    dmAccount_ = accountId;
}

QString AttachmentFiles::outgoingPath() {
    unsigned char raw[16];
    randombytes_buf(raw, sizeof(raw));
    QDir().mkpath(outgoingDir());
    return outgoingDir() + QLatin1Char('/')
         + QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(raw), sizeof(raw)).toHex());
}

qint64 AttachmentFiles::maxBlobBytes(qint64 fileBytes) {
    return crypto::FileCrypto::sealedSize(fileBytes);
}

QString AttachmentFiles::pathFor(const QString& id, bool dm) const {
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

AttachmentFiles::Status AttachmentFiles::statusFor(const File& f, bool dm) {
    known_.insert(f.id, f);
    if (dm) dmIds_.insert(f.id);
    auto it = status_.find(f.id);
    if (it != status_.end()) return *it;
    Status s;
    if (failed_.contains(f.id)) s.state = State::Failed;
    else if (!existing(f.id, dm).isEmpty()) s.state = State::Ready;
    // Remembered, so drawing the card again does not ask the disk again.
    status_.insert(f.id, s);
    return s;
}

void AttachmentFiles::fetch(const File& f, bool dm) {
    const Status s = statusFor(f, dm);
    if (s.state == State::Ready || s.state == State::Loading) return;
    Status& st = status_[f.id];
    const QString path = pathFor(f.id, dm);
    if (!transfer_ || path.isEmpty()) {
        st.state = State::Failed;
        failed_.insert(f.id, false);
        emit changed(f.id);
        return;
    }
    failed_.remove(f.id);
    st.state = State::Loading;
    st.received = 0;
    st.total = maxBlobBytes(f.bytes);
    transfer_->fetchToFile(f.id, path + QStringLiteral(".part"), maxBlobBytes(f.bytes));
    emit changed(f.id);
}

void AttachmentFiles::collect(const File& f, bool persist) {
    known_.insert(f.id, f);
    dmIds_.insert(f.id);
    if (!persist) ephemeralIds_.insert(f.id);
    fetch(f, true);
}

void AttachmentFiles::addOwn(const File& f, const QString& sealedPath, bool dm, bool persist) {
    known_.insert(f.id, f);
    if (dm) dmIds_.insert(f.id);
    if (dm && !persist) ephemeralIds_.insert(f.id);
    const QString path = pathFor(f.id, dm);
    if (path.isEmpty()) {
        QFile::remove(sealedPath);
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile::remove(path);
    if (!QFile::rename(sealedPath, path)) {
        QFile::remove(sealedPath);
        return;
    }
    Status& s = status_[f.id];
    s.state = State::Ready;
    emit changed(f.id);
}

void AttachmentFiles::onProgress(const QString& id, qint64 received, qint64 total) {
    auto it = status_.find(id);
    if (it == status_.end() || it->state != State::Loading) return;
    it->received = received;
    it->total = total;
    emit changed(id);
}

void AttachmentFiles::onSaved(const QString& id, const QString& partPath) {
    auto it = status_.find(id);
    if (it == status_.end() || it->state != State::Loading || !known_.contains(id)) {
        QFile::remove(partPath);
        return;
    }
    const File f = known_.value(id);
    const bool dm = dmIds_.contains(id);
    QString finalPath = partPath;
    finalPath.chop(5);   // ".part"

    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, f, dm]() {
        const bool ok = watcher->result();
        watcher->deleteLater();
        Status& s = status_[f.id];
        // The server's copy of a DM file goes once this client has one, or
        // once it is plain that what it holds is not the file.
        if (dm && transfer_) transfer_->release(f.id);
        if (ok) {
            s.state = State::Ready;
            if (!dm && ++writesSincePrune_ >= 10) pruneCache();
            if (pendingSaves_.contains(f.id)) {
                const QString to = pendingSaves_.take(f.id);
                decryptTo(f, existing(f.id, dm), to);
            }
        } else {
            s.state = State::Failed;
            failed_.insert(f.id, true);
            if (pendingSaves_.remove(f.id)) emit saveFailed(f.id);
        }
        emit changed(f.id);
    });
    watcher->setFuture(QtConcurrent::run([partPath, finalPath, f]() {
        // Kept only if it is the file its message describes, whole and under its key.
        if (!verify(partPath, f)) {
            QFile::remove(partPath);
            return false;
        }
        QFile::remove(finalPath);
        return QFile::rename(partPath, finalPath);
    }));
}

void AttachmentFiles::onFailed(const QString& id, const QString& error) {
    auto it = status_.find(id);
    if (it == status_.end() || it->state != State::Loading) return;
    it->state = State::Failed;
    failed_.insert(id, error != QLatin1String("DISCONNECTED"));
    if (pendingSaves_.remove(id)) emit saveFailed(id);
    emit changed(id);
}

void AttachmentFiles::saveAs(const File& f, bool dm, const QString& path) {
    const Status s = statusFor(f, dm);
    if (s.state == State::Ready) {
        decryptTo(f, existing(f.id, dm), path);
        return;
    }
    pendingSaves_.insert(f.id, path);
    if (s.state == State::Failed) {
        // Asked for again: one that failed for want of a connection gets another go.
        if (failed_.value(f.id, true)) {
            pendingSaves_.remove(f.id);
            emit saveFailed(f.id);
            return;
        }
        failed_.remove(f.id);
        status_[f.id].state = State::Remote;
    }
    fetch(f, dm);
}

void AttachmentFiles::decryptTo(const File& f, const QString& sealed, const QString& path) {
    if (sealed.isEmpty()) {
        emit saveFailed(f.id);
        return;
    }
    status_[f.id].saving = true;
    emit changed(f.id);

    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, f, path]() {
        const bool ok = watcher->result();
        watcher->deleteLater();
        Status& s = status_[f.id];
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
        return out.commit();
    }));
}

QIODevice* AttachmentFiles::openReader(const File& f, bool dm, QObject* parent) {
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
    for (const File& f : files) {
        if (release && transfer_) transfer_->release(f.id);
        for (const QString& p : { pathFor(f.id, true), ephemeralDir() + QLatin1Char('/') + f.id })
            if (!p.isEmpty()) QFile::remove(p);
        status_.remove(f.id);
        failed_.remove(f.id);
        pendingSaves_.remove(f.id);
        emit changed(f.id);
    }
}

void AttachmentFiles::clear() {
    known_.clear();
    status_.clear();
    failed_.clear();
    dmIds_.clear();
    ephemeralIds_.clear();
    pendingSaves_.clear();
    dmAccount_.clear();
    QDir(ephemeralDir()).removeRecursively();
}

void AttachmentFiles::retryTransient() {
    for (auto it = failed_.begin(); it != failed_.end();) {
        if (!it.value()) {
            const QString id = it.key();
            it = failed_.erase(it);
            status_.remove(id);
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
