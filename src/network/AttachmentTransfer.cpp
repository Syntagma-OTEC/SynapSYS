#include "AttachmentTransfer.h"

#include "PeerRef.h"
#include "SocketManager.h"
#include "SecureProtocol.h"
#include "src/utils/AppPaths.h"

#include <QTimer>
#include <QDir>
#include <QRegularExpression>
#include <QFile>
#include <QFileInfo>

namespace synapsys::network {

namespace {
    /** @brief Whether a server-supplied attachment id has the one shape an id has: 32 hex digits. */
    bool isAttachmentId(const QString& id) {
        static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
        return shape.match(id).hasMatch();
    }
}

namespace {
    /** @brief Largest chunk the server sends; anything bigger is not a chunk. */
    constexpr qint64 kMaxChunkBytes = 256 * 1024;

    /** @brief Most chunks an image may have: ten megabytes in chunks of that size, and one over. */
    constexpr int kMaxChunksPerFile = 41;
}

AttachmentTransfer::AttachmentTransfer(SocketManager* socket, QObject* parent)
    : QObject(parent), socket_(socket) {}

QString AttachmentTransfer::upload(const QByteArray& blob, const QString& toUserId) {
    const QString ref = QStringLiteral("u%1").arg(++nextRef_);

    Upload u;
    u.blob = blob;
    u.size = blob.size();
    u.toUserId = toUserId;

    uploads_.insert(ref, u);
    uploadQueue_.append(ref);
    startSoon();
    return ref;
}

QString AttachmentTransfer::uploadFile(const QString& path, const QString& toUserId) {
    auto file = std::make_shared<QFile>(path);
    if (!file->open(QIODevice::ReadOnly) || file->size() <= 0) return {};

    const QString ref = QStringLiteral("u%1").arg(++nextRef_);
    Upload u;
    u.file = file;
    u.size = file->size();
    u.toUserId = toUserId;

    uploads_.insert(ref, u);
    uploadQueue_.append(ref);
    startSoon();
    return ref;
}

void AttachmentTransfer::startSoon() {
    // Begun on the next pass, never inside upload(): a failure to send says so by the ref the caller has by then.
    QTimer::singleShot(0, this, &AttachmentTransfer::startUploads);
}

void AttachmentTransfer::startUploads() {
    while (!uploadQueue_.isEmpty() && uploads_.size() - uploadQueue_.size() < kActiveUploads) {
        const QString ref = uploadQueue_.takeFirst();
        const Upload& u = uploads_[ref];
        QJsonObject begin{ {"ref", ref}, {"size", u.size} };
        begin["scope"] = u.toUserId.isEmpty() ? QStringLiteral("channel") : QStringLiteral("dm");

        // A linked server's person (17g-3): their userId and their server's fingerprint (toServer); the home server
        // keeps it for the send that pushes it. An address nobody was found at, or a server not known, gets nothing.
        if (peer::isRemote(u.toUserId)) {
            const QString fingerprint = fingerprintOf_ ? fingerprintOf_(u.toUserId) : QString();
            if (peer::isUnanswered(u.toUserId) || fingerprint.isEmpty()) {
                failUpload(ref, QStringLiteral("NO_DM_SESSION"));
                continue;
            }
            begin["toUserId"] = peer::userIdOf(u.toUserId);
            begin["toServer"] = fingerprint;
        } else if (!u.toUserId.isEmpty()) {
            begin["toUserId"] = u.toUserId;
        }
        if (!socket_->sendRequest(MAGIC_ATTACH_BEGIN, begin)) failUpload(ref, QStringLiteral("DISCONNECTED"));
    }
}

void AttachmentTransfer::pumpUpload(const QString& ref) {
    auto it = uploads_.find(ref);
    if (it == uploads_.end()) return;

    while (it->nextToSend < it->chunkCount && it->nextToSend - it->acked < kUploadWindow) {
        const int index = it->nextToSend++;
        const qint64 offset = qint64(index) * it->chunkSize;
        QByteArray piece;
        if (it->file) {
            // A chunk read as it goes: the file is never in memory whole.
            if (it->file->seek(offset)) piece = it->file->read(std::min<qint64>(it->chunkSize, it->size - offset));
            if (piece.isEmpty()) {
                failUpload(ref, QStringLiteral("READ_FAILED"));
                return;
            }
        } else {
            piece = it->blob.mid(offset, it->chunkSize);
        }

        if (!socket_->sendRequest(MAGIC_ATTACH_CHUNK, {
                {"attachmentId", it->attachmentId},
                {"index", index},
                {"data", QString::fromLatin1(piece.toBase64())}
            })) {
            failUpload(ref, QStringLiteral("DISCONNECTED"));
            return;
        }
    }
}

void AttachmentTransfer::failUpload(const QString& ref, const QString& error) {
    auto it = uploads_.find(ref);
    if (it == uploads_.end()) return;

    if (!it->attachmentId.isEmpty()) refById_.remove(it->attachmentId);
    uploads_.erase(it);
    uploadQueue_.removeAll(ref);
    emit uploadFailed(ref, error);
    startUploads();
}

void AttachmentTransfer::cancelUpload(const QString& ref) {
    auto it = uploads_.find(ref);
    if (it == uploads_.end()) return;

    if (!it->attachmentId.isEmpty()) {
        socket_->sendRequest(MAGIC_ATTACH_RELEASE, {{"attachmentId", it->attachmentId}});
        refById_.remove(it->attachmentId);
    }

    // One whose beginning is still unanswered is released when the answer comes.
    uploads_.erase(it);
    uploadQueue_.removeAll(ref);
    startUploads();
}

void AttachmentTransfer::fetchToFile(const QString& attachmentId, const QString& path, qint64 maxBytes) {
    if (!isAttachmentId(attachmentId) || fetches_.contains(attachmentId) || path.isEmpty() || maxBytes <= 0) return;
    targets_.insert(attachmentId, Target{ path, maxBytes });
    fetch(attachmentId);
}

bool AttachmentTransfer::isFetching(const QString& attachmentId) const {
    return fetches_.contains(attachmentId) || fetchQueue_.contains(attachmentId);
}

void AttachmentTransfer::fetch(const QString& attachmentId) {
    if (!isAttachmentId(attachmentId) || fetches_.contains(attachmentId)) return;

    // Asked again: moved to the front, it is wanted now.
    fetchQueue_.removeAll(attachmentId);
    fetchQueue_.append(attachmentId);
    startFetches();
}

void AttachmentTransfer::startFetches() {
    while (!fetchQueue_.isEmpty() && fetches_.size() < kActiveFetches) {
        const QString id = fetchQueue_.takeLast();
        Fetch& f = fetches_[id];
        if (auto t = targets_.constFind(id); t != targets_.constEnd()) {
            f.path = t->path;
            f.maxBytes = t->maxBytes;
            targets_.erase(t);
        }

        f.nextToAsk = 1;
        if (!socket_->sendRequest(MAGIC_ATTACH_FETCH, {{"attachmentId", id}, {"index", 0}}))
            failFetch(id, QStringLiteral("DISCONNECTED"));
    }
}

void AttachmentTransfer::pumpFetch(const QString& id) {
    auto it = fetches_.find(id);
    if (it == fetches_.end()) return;

    while (it->nextToAsk < it->chunkCount && it->nextToAsk - it->received < kFetchWindow) {
        if (!socket_->sendRequest(MAGIC_ATTACH_FETCH, {{"attachmentId", id}, {"index", it->nextToAsk++}})) {
            failFetch(id, QStringLiteral("DISCONNECTED"));
            return;
        }
    }
}

void AttachmentTransfer::release(const QString& attachmentId) {
    socket_->sendRequest(MAGIC_ATTACH_RELEASE, {{"attachmentId", attachmentId}});
}

void AttachmentTransfer::failFetch(const QString& id, const QString& error) {
    auto it = fetches_.find(id);
    if (it != fetches_.end()) {
        if (it->out) {
            it->out->close();
            it->out->remove();
        }
        fetches_.erase(it);
    }
    emit fetchFailed(id, error);
}

bool AttachmentTransfer::takeChunk(Fetch& f, int index, const QByteArray& data) {
    if (index < 0 || index >= f.chunkCount || index >= f.have.size()) return false;

    // Asked twice, answered twice: the first answer stands, and the second
    // does not count towards the whole, or a repeated chunk could stand in
    // for a missing one.
    if (f.have[index]) return true;

    if (!f.out) {
        // In memory too, no chunk is bigger than a chunk, and all of them
        // together are no more than the size that was promised.
        if (data.isEmpty() || data.size() > kMaxChunkBytes || f.bytes + data.size() > f.size) return false;
        f.chunks[index] = data;
        f.have[index] = true;
        ++f.received;
        f.bytes += data.size();
        return true;
    }

    // On disk, each chunk at its place: every one but the last is full-sized,
    // and the last makes up the size, so nothing lands anywhere it was not promised.
    const qint64 expected = index < f.chunkCount - 1 ? kMaxChunkBytes : f.size - qint64(f.chunkCount - 1) * kMaxChunkBytes;
    if (data.size() != expected) return false;
    if (!f.out->seek(qint64(index) * kMaxChunkBytes) || f.out->write(data) != data.size()) return false;
    f.have[index] = true;
    ++f.received;
    f.bytes += data.size();
    return true;
}

void AttachmentTransfer::reset() {
    const QStringList refs = uploads_.keys();
    const QStringList active = fetches_.keys();
    const QVector<QString> queued = fetchQueue_;

    for (Fetch& f : fetches_) {
        if (!f.out) continue;
        f.out->close();
        f.out->remove();
    }

    uploads_.clear();
    uploadQueue_.clear();
    refById_.clear();
    fetches_.clear();
    fetchQueue_.clear();
    targets_.clear();

    for (const QString& ref : refs) emit uploadFailed(ref, QStringLiteral("DISCONNECTED"));
    for (const QString& id : active) emit fetchFailed(id, QStringLiteral("DISCONNECTED"));
    for (const QString& id : queued) emit fetchFailed(id, QStringLiteral("DISCONNECTED"));
}

void AttachmentTransfer::handleFrame(quint32 magic, const QJsonObject& obj) {
    const QString error = obj["error"].toString();

    if (magic == MAGIC_ATTACH_BEGIN_RESPONSE) {
        const QString ref = obj["ref"].toString();
        const QString id = obj["attachmentId"].toString();
        auto it = uploads_.find(ref);
        if (it == uploads_.end()) {
            // Cancelled while its beginning was on the way.
            if (isAttachmentId(id)) release(id);
            return;
        }

        // The id names files on this disk from here on, so it has to be
        // shaped like one before it is believed.
        if (!error.isEmpty() || !isAttachmentId(id)) return failUpload(ref, error.isEmpty() ? QStringLiteral("SERVER_ERROR") : error);

        it->attachmentId = id;
        it->chunkSize = obj["chunkSize"].toInt();
        it->chunkCount = obj["chunkCount"].toInt();
        if (it->chunkSize <= 0 || qint64(it->chunkCount) * it->chunkSize < it->size)
            return failUpload(ref, QStringLiteral("SERVER_ERROR"));

        refById_.insert(id, ref);
        pumpUpload(ref);
        return;
    }

    if (magic == MAGIC_ATTACH_CHUNK_RESPONSE) {
        const QString ref = refById_.value(obj["attachmentId"].toString());
        auto it = uploads_.find(ref);
        if (ref.isEmpty() || it == uploads_.end()) return;
        if (!error.isEmpty()) return failUpload(ref, error);

        // Only an index this upload has: one outside it would overflow, or
        // claim chunks that were never sent.
        const int index = obj["index"].toInt(-1);
        if (index < 0 || index >= it->chunkCount) return;
        it->acked = std::max(it->acked, index + 1);
        const qint64 total = it->size;
        emit uploadProgress(ref, std::min<qint64>(qint64(it->acked) * it->chunkSize, total), total);

        if (obj["stored"].toBool()) {
            const QString id = it->attachmentId;
            refById_.remove(id);
            uploads_.erase(it);
            emit uploadFinished(ref, id);
            startUploads();
            return;
        }

        pumpUpload(ref);
        return;
    }

    if (magic == MAGIC_ATTACH_FETCH_RESPONSE) {
        const QString id = obj["attachmentId"].toString();
        auto it = fetches_.find(id);
        if (it == fetches_.end()) return;
        if (!error.isEmpty()) {
            failFetch(id, error);
            startFetches();
            return;
        }

        const int index = obj["index"].toInt(-1);
        const int count = obj["chunkCount"].toInt();
        if (it->chunkCount < 0) {
            // The size is only a hint for the buffer; it still has to fit the
            // chunks it claims, or the reservation would be whatever was said.
            // To disk, it also has to be no more than the message said.
            const qint64 size = obj["size"].toInteger();
            const bool toDisk = !it->path.isEmpty();
            const qint64 maxChunks = toDisk ? (it->maxBytes + kMaxChunkBytes - 1) / kMaxChunkBytes : kMaxChunksPerFile;
            if (count <= 0 || count > maxChunks || size <= 0 || size > qint64(count) * kMaxChunkBytes
                || size <= qint64(count - 1) * kMaxChunkBytes || (toDisk && size > it->maxBytes)) {
                failFetch(id, QStringLiteral("SERVER_ERROR"));
                startFetches();
                return;
            }

            it->chunkCount = count;
            it->size = size;
            it->have = QVector<bool>(count, false);

            if (toDisk) {
                synapsys::utils::makePrivateDir(QFileInfo(it->path).absolutePath());
                it->out = std::make_shared<QFile>(it->path);
                if (!it->out->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    it->out.reset();
                    failFetch(id, QStringLiteral("WRITE_FAILED"));
                    startFetches();
                    return;
                }
            } else {
                it->chunks.resize(count);
            }
        }

        if (!takeChunk(*it, index, QByteArray::fromBase64(obj["data"].toString().toLatin1()))) {
            failFetch(id, QStringLiteral("SERVER_ERROR"));
            startFetches();
            return;
        }

        emit fetchProgress(id, it->bytes, it->size);

        if (it->received == it->chunkCount && it->out) {
            const QString path = it->path;
            it->out->close();
            fetches_.erase(it);
            emit fetchSaved(id, path);
            startFetches();
            return;
        }

        if (it->received == it->chunkCount) {
            QByteArray blob;
            blob.reserve(it->size);
            for (const QByteArray& piece : it->chunks) blob += piece;
            fetches_.erase(it);
            emit fetchFinished(id, blob);
            startFetches();
            return;
        }

        pumpFetch(id);
    }
}

}
