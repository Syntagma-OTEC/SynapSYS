#include "AttachmentTransfer.h"

#include "PeerRef.h"
#include "SocketManager.h"
#include "src/shared/SecureProtocol.h"
#include "src/utils/AppPaths.h"

#include <QTimer>
#include <QDir>
#include <QRegularExpression>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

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

    /** @brief Hub files named at once; past it the longest unused go (the lists name theirs again as they show). */
    constexpr int kMaxHubFiles = 50000;

    /** @brief Ids ever named as hub files that are remembered as such (never fetched from this server as plain files). */
    constexpr int kMaxHubIdsKnown = 200000;

    /** @brief Drops the oldest tenth of @p stamps (and of @p alongside) to make room. */
    template <typename Map>
    void dropOldest(QHash<QString, quint64>& stamps, Map* alongside, const QHash<QString, QString>& busy) {
        QVector<quint64> all;
        all.reserve(stamps.size());
        for (const quint64 s : std::as_const(stamps)) all.append(s);
        const qsizetype cut = all.size() / 10;
        std::nth_element(all.begin(), all.begin() + cut, all.end());
        const quint64 threshold = all.isEmpty() ? 0 : all[cut];
        for (auto it = stamps.begin(); it != stamps.end();) {
            const bool inUse = std::find(busy.cbegin(), busy.cend(), it.key()) != busy.cend();
            if (it.value() <= threshold && !inUse) {
                if (alongside) alongside->remove(it.key());
                it = stamps.erase(it);
            } else {
                ++it;
            }
        }
    }

    /** @brief An id no file has: what a token gets that names a file its hub post does not list. */
    bool isNoFile(const QString& id) { return id == QString(32, QLatin1Char('0')); }

    /** @return A fresh BLAKE2b-256 state for a blob's hash. */
    std::shared_ptr<crypto_generichash_state> newHash() {
        auto state = std::make_shared<crypto_generichash_state>();
        crypto_generichash_init(state.get(), nullptr, 0, 32);
        return state;
    }

    void addToHash(crypto_generichash_state* state, const QByteArray& data) {
        crypto_generichash_update(state, reinterpret_cast<const unsigned char*>(data.constData()), static_cast<unsigned long long>(data.size()));
    }

    QByteArray finalHash(crypto_generichash_state* state) {
        QByteArray out(32, 0);
        crypto_generichash_final(state, reinterpret_cast<unsigned char*>(out.data()), 32);
        return out;
    }
}

QString AttachmentTransfer::hubTarget(const QString& hostFp, const QString& hub) {
    return QStringLiteral("hub:") + hostFp + QLatin1Char('/') + hub;
}

bool AttachmentTransfer::isHubTarget(const QString& target) {
    if (!target.startsWith(QLatin1String("hub:"))) return false;
    const QStringList parts = target.mid(4).split(QLatin1Char('/'));
    static const QRegularExpression fp(QStringLiteral("\\A([0-9a-f]{64})?\\z"));
    return parts.size() == 2 && fp.match(parts[0]).hasMatch() && isAttachmentId(parts[1]);
}

void AttachmentTransfer::setHubFile(const QString& localId, const HubFile& file) {
    if (!isAttachmentId(localId) || !isAttachmentId(file.wireId) || file.hash.size() != 32) return;
    // Bounded by use: the longest unused go first, never one being fetched (review 6).
    if (hubFiles_.size() >= kMaxHubFiles && !hubFiles_.contains(localId)) dropOldest(hubStamp_, &hubFiles_, localByWire_);
    if (hubKnown_.size() >= kMaxHubIdsKnown && !hubKnown_.contains(localId)) dropOldest<QHash<QString, HubFile>>(hubKnown_, nullptr, localByWire_);
    hubFiles_.insert(localId, file);
    hubStamp_.insert(localId, ++hubClock_);
    hubKnown_.insert(localId, hubClock_);
}

void AttachmentTransfer::clearHubFiles() {
    hubFiles_.clear();
    hubStamp_.clear();
    hubKnown_.clear();
    ++generation_;   // a retry waiting for its time is for a login that ended
}

AttachmentTransfer::AttachmentTransfer(SocketManager* socket, QObject* parent)
    : QObject(parent), socket_(socket) {}

QString AttachmentTransfer::upload(const QByteArray& blob, const QString& toUserId) {
    const QString ref = QStringLiteral("u%1").arg(++nextRef_);

    Upload u;
    u.blob = blob;
    u.size = blob.size();
    u.toUserId = toUserId;
    if (isHubTarget(toUserId)) u.hash = newHash();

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
    if (isHubTarget(toUserId)) u.hash = newHash();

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

        // A hub's file (protocol 66): to the home server, for the hub on its host (empty: this server).
        if (isHubTarget(u.toUserId)) {
            const QStringList parts = u.toUserId.mid(4).split(QLatin1Char('/'));
            begin["scope"] = QStringLiteral("hub");
            begin["hostFp"] = parts[0];
            begin["hub"] = parts[1];
            if (!socket_->sendRequest(MAGIC_ATTACH_BEGIN, begin)) failUpload(ref, QStringLiteral("DISCONNECTED"));
            continue;
        }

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

        // A hub file's hash, as the chunks go: in order, each once.
        if (it->hash) addToHash(it->hash.get(), piece);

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

    // A token naming a file its hub post does not list: nothing to ask anyone for. Said on the next pass, once the
    // caller has marked it as loading.
    if (isNoFile(attachmentId)) {
        targets_.remove(attachmentId);
        QTimer::singleShot(0, this, [this, attachmentId] { emit fetchFailed(attachmentId, QStringLiteral("NOT_FOUND")); });
        return;
    }

    // An id named as a hub's file and no longer remembered with its host and hash: never asked of this server as a plain
    // file (it would come unchecked). Its list names it again when it shows.
    if (!hubFiles_.contains(attachmentId) && hubKnown_.contains(attachmentId)) {
        targets_.remove(attachmentId);
        QTimer::singleShot(0, this, [this, attachmentId] { emit fetchFailed(attachmentId, QStringLiteral("NOT_FOUND")); });
        return;
    }
    if (hubFiles_.contains(attachmentId)) hubStamp_.insert(attachmentId, ++hubClock_);

    // Asked again: moved to the front, it is wanted now.
    fetchQueue_.removeAll(attachmentId);
    fetchQueue_.append(attachmentId);
    startFetches();
}

void AttachmentTransfer::startFetches() {
    while (!fetchQueue_.isEmpty() && fetches_.size() < kActiveFetches) {
        // The newest first. Answers name only the id asked for, so two fetches asking the server for the same id never
        // run at once: a hub file whose host id is under way, or one of this server's of that id, waits its turn.
        int pick = -1;
        for (int i = int(fetchQueue_.size()) - 1; i >= 0 && pick < 0; --i) {
            const QString& candidate = fetchQueue_[i];
            const auto hub = hubFiles_.constFind(candidate);
            const QString wire = hub != hubFiles_.constEnd() ? hub->wireId : candidate;
            const bool busy = localByWire_.contains(wire) || fetches_.contains(wire);
            if (!busy) pick = i;
        }
        if (pick < 0) return;
        const QString id = fetchQueue_.takeAt(pick);
        Fetch& f = fetches_[id];
        if (auto t = targets_.constFind(id); t != targets_.constEnd()) {
            f.path = t->path;
            f.maxBytes = t->maxBytes;
            targets_.erase(t);
        }

        // A hub's file: asked of its host by the id it keeps, hashed as it comes.
        if (const auto hub = hubFiles_.constFind(id); hub != hubFiles_.constEnd()) {
            f.wireId = hub->wireId;
            f.hostFp = hub->hostFp;
            f.hub = hub->hub;
            f.hash = newHash();
            localByWire_.insert(f.wireId, id);
        }

        f.nextToAsk = 1;
        if (!socket_->sendRequest(MAGIC_ATTACH_FETCH, fetchBody(id, f, 0)))
            failFetch(id, QStringLiteral("DISCONNECTED"));
    }
}

QJsonObject AttachmentTransfer::fetchBody(const QString& id, const Fetch& f, int index) const {
    if (f.wireId.isEmpty()) return {{"attachmentId", id}, {"index", index}};
    return {{"attachmentId", f.wireId}, {"index", index}, {"hostFp", f.hostFp}, {"hub", f.hub}};
}

void AttachmentTransfer::hashChunk(Fetch& f, int index, const QByteArray& data) {
    if (!f.hash) return;
    if (index != f.hashed) {
        f.early.insert(index, data);
        return;
    }
    addToHash(f.hash.get(), data);
    ++f.hashed;
    for (auto it = f.early.find(f.hashed); it != f.early.end(); it = f.early.find(f.hashed)) {
        addToHash(f.hash.get(), *it);
        f.early.erase(it);
        ++f.hashed;
    }
}

bool AttachmentTransfer::hashOk(const QString& id, Fetch& f) const {
    if (!f.hash) return true;
    const auto hub = hubFiles_.constFind(id);
    if (f.hashed != f.chunkCount || hub == hubFiles_.constEnd()) return false;
    return finalHash(f.hash.get()) == hub->hash;
}

void AttachmentTransfer::pumpFetch(const QString& id) {
    auto it = fetches_.find(id);
    if (it == fetches_.end()) return;

    // A hub file's window moves with its hash, so chunks held for it out of order stay a window's worth (review 5).
    while (it->nextToAsk < it->chunkCount && it->nextToAsk - (it->hash ? it->hashed : it->received) < kFetchWindow) {
        if (!socket_->sendRequest(MAGIC_ATTACH_FETCH, fetchBody(id, *it, it->nextToAsk++))) {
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
        if (!it->wireId.isEmpty()) localByWire_.remove(it->wireId);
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
    localByWire_.clear();
    ++generation_;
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
            const auto hash = it->hash;
            const bool whole = it->nextToSend == it->chunkCount;
            refById_.remove(id);
            uploads_.erase(it);
            if (hash) {
                // Stored before every chunk was read is not a blob this client hashed: not one a post can name.
                if (!whole) {
                    emit uploadFailed(ref, QStringLiteral("SERVER_ERROR"));
                    startUploads();
                    return;
                }
                emit uploadHashed(ref, QString::fromLatin1(finalHash(hash.get()).toHex()));
            }
            emit uploadFinished(ref, id);
            startUploads();
            return;
        }

        pumpUpload(ref);
        return;
    }

    if (magic == MAGIC_ATTACH_FETCH_RESPONSE) {
        // A hub file's answer names the host's id: the fetch is under the id this client keeps it by.
        const QString wire = obj["attachmentId"].toString();
        const QString id = localByWire_.value(wire, wire);
        auto it = fetches_.find(id);
        if (it == fetches_.end()) return;

        // A hub file's host busy (its file lane spent, more files at once than a member may fetch): only that chunk is
        // asked again after the time it names; what came stays (the .part too). It fails only after kMaxRateRetries
        // refusals in a row with no chunk landing between them.
        if (error == QLatin1String("RATE_LIMITED") && !it->wireId.isEmpty() && it->refusals < kMaxRateRetries) {
            ++it->refusals;
            int index = obj["index"].toInt(-1);
            if (index < 0 || index >= std::max(1, it->nextToAsk) || (index < it->have.size() && it->have[index])) {
                // Not said which: the first one asked and not in yet.
                index = 0;
                while (index < it->have.size() && index < it->nextToAsk && it->have[index]) ++index;
            }
            const int seconds = std::clamp(obj["retryAfterSeconds"].toInt(2), 1, 30);
            QTimer::singleShot(seconds * 1000, this, [this, id, index, generation = generation_] {
                if (generation != generation_) return;   // the connection or the login went meanwhile
                const auto again = fetches_.constFind(id);
                if (again == fetches_.constEnd()) return;
                if (!socket_->sendRequest(MAGIC_ATTACH_FETCH, fetchBody(id, *again, index))) failFetch(id, QStringLiteral("DISCONNECTED"));
            });
            return;
        }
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
            // A hub file is the size its post's host said, when it said one.
            const auto hub = hubFiles_.constFind(id);
            const bool wrongSize = !it->wireId.isEmpty() && hub != hubFiles_.constEnd() && hub->size > 0 && size != hub->size;
            if (count <= 0 || count > maxChunks || size <= 0 || size > qint64(count) * kMaxChunkBytes
                || size <= qint64(count - 1) * kMaxChunkBytes || (toDisk && size > it->maxBytes) || wrongSize) {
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

        const QByteArray data = QByteArray::fromBase64(obj["data"].toString().toLatin1());
        const bool fresh = index >= 0 && index < it->have.size() && !it->have[index];
        // A hub file's chunk that was not asked for is not one: nothing is held for it (review 5).
        if ((it->hash && index >= it->nextToAsk) || !takeChunk(*it, index, data)) {
            failFetch(id, QStringLiteral("SERVER_ERROR"));
            startFetches();
            return;
        }
        if (fresh) {
            hashChunk(*it, index, data);
            it->refusals = 0;   // progress: the refusals in a row start over
        }

        emit fetchProgress(id, it->bytes, it->size);

        // A hub file whose blob is not the one its post signed: never handed on, so never decrypted (protocol 66).
        if (it->received == it->chunkCount && !hashOk(id, *it)) {
            failFetch(id, QStringLiteral("HASH_MISMATCH"));
            startFetches();
            return;
        }
        if (it->received == it->chunkCount && !it->wireId.isEmpty()) localByWire_.remove(it->wireId);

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
