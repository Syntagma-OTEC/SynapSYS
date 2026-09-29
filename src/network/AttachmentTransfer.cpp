#include "AttachmentTransfer.h"

#include "SocketManager.h"
#include "SecureProtocol.h"

namespace synapsys::network {

namespace {
    /** @brief Largest chunk the server sends; anything bigger is not a chunk. */
    constexpr qint64 kMaxChunkBytes = 256 * 1024;

    /** @brief Most chunks a file may have: ten megabytes in chunks of that size, and one over. */
    constexpr int kMaxChunksPerFile = 41;
}

AttachmentTransfer::AttachmentTransfer(SocketManager* socket, QObject* parent)
    : QObject(parent), socket_(socket) {}

QString AttachmentTransfer::upload(const QByteArray& blob, const QString& toUserId) {
    const QString ref = QStringLiteral("u%1").arg(++nextRef_);
    Upload u;
    u.blob = blob;
    u.toUserId = toUserId;
    uploads_.insert(ref, u);
    uploadQueue_.append(ref);
    startUploads();
    return ref;
}

void AttachmentTransfer::startUploads() {
    while (!uploadQueue_.isEmpty() && uploads_.size() - uploadQueue_.size() < kActiveUploads) {
        const QString ref = uploadQueue_.takeFirst();
        const Upload& u = uploads_[ref];
        QJsonObject begin{ {"ref", ref}, {"size", u.blob.size()} };
        begin["scope"] = u.toUserId.isEmpty() ? QStringLiteral("channel") : QStringLiteral("dm");
        if (!u.toUserId.isEmpty()) begin["toUserId"] = u.toUserId;
        if (!socket_->sendRequest(MAGIC_ATTACH_BEGIN, begin)) failUpload(ref, QStringLiteral("DISCONNECTED"));
    }
}

void AttachmentTransfer::pumpUpload(const QString& ref) {
    auto it = uploads_.find(ref);
    if (it == uploads_.end()) return;
    while (it->nextToSend < it->chunkCount && it->nextToSend - it->acked < kUploadWindow) {
        const int index = it->nextToSend++;
        const QByteArray piece = it->blob.mid(qsizetype(index) * it->chunkSize, it->chunkSize);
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

void AttachmentTransfer::fetch(const QString& attachmentId) {
    if (fetches_.contains(attachmentId)) return;
    // Asked again: moved to the front, it is wanted now.
    fetchQueue_.removeAll(attachmentId);
    fetchQueue_.append(attachmentId);
    startFetches();
}

void AttachmentTransfer::startFetches() {
    while (!fetchQueue_.isEmpty() && fetches_.size() < kActiveFetches) {
        const QString id = fetchQueue_.takeLast();
        Fetch& f = fetches_[id];
        f.nextToAsk = 1;
        if (!socket_->sendRequest(MAGIC_ATTACH_FETCH, {{"attachmentId", id}, {"index", 0}})) {
            fetches_.remove(id);
            emit fetchFailed(id, QStringLiteral("DISCONNECTED"));
        }
    }
}

void AttachmentTransfer::pumpFetch(const QString& id) {
    auto it = fetches_.find(id);
    if (it == fetches_.end()) return;
    while (it->nextToAsk < it->chunkCount && it->nextToAsk - it->received < kFetchWindow) {
        if (!socket_->sendRequest(MAGIC_ATTACH_FETCH, {{"attachmentId", id}, {"index", it->nextToAsk++}})) {
            fetches_.erase(it);
            emit fetchFailed(id, QStringLiteral("DISCONNECTED"));
            return;
        }
    }
}

void AttachmentTransfer::release(const QString& attachmentId) {
    socket_->sendRequest(MAGIC_ATTACH_RELEASE, {{"attachmentId", attachmentId}});
}

void AttachmentTransfer::reset() {
    const QStringList refs = uploads_.keys();
    const QStringList active = fetches_.keys();
    const QVector<QString> queued = fetchQueue_;
    uploads_.clear();
    uploadQueue_.clear();
    refById_.clear();
    fetches_.clear();
    fetchQueue_.clear();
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
            if (!id.isEmpty()) release(id);
            return;
        }
        if (!error.isEmpty() || id.isEmpty()) return failUpload(ref, error.isEmpty() ? QStringLiteral("SERVER_ERROR") : error);
        it->attachmentId = id;
        it->chunkSize = obj["chunkSize"].toInt();
        it->chunkCount = obj["chunkCount"].toInt();
        if (it->chunkSize <= 0 || qint64(it->chunkCount) * it->chunkSize < it->blob.size())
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

        it->acked = std::max(it->acked, obj["index"].toInt() + 1);
        const qint64 total = it->blob.size();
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
            fetches_.erase(it);
            emit fetchFailed(id, error);
            startFetches();
            return;
        }

        const int index = obj["index"].toInt(-1);
        const int count = obj["chunkCount"].toInt();
        if (it->chunkCount < 0) {
            // The size is only a hint for the buffer; it still has to fit the
            // chunks it claims, or the reservation would be whatever was said.
            const qint64 size = obj["size"].toInteger();
            if (count <= 0 || count > kMaxChunksPerFile || size < 0 || size > qint64(count) * kMaxChunkBytes) {
                fetches_.erase(it);
                emit fetchFailed(id, QStringLiteral("SERVER_ERROR"));
                startFetches();
                return;
            }
            it->chunkCount = count;
            it->chunks.resize(count);
            it->size = size;
        }
        if (index >= 0 && index < it->chunkCount && it->chunks[index].isEmpty()) {
            it->chunks[index] = QByteArray::fromBase64(obj["data"].toString().toLatin1());
            ++it->received;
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
