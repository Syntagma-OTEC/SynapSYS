#include "GifService.h"

#include "src/store/GifFavorites.h"
#include "SocketManager.h"
#include "src/shared/SecureProtocol.h"
#include "src/media/PictureMovie.h"

#include <QJsonArray>

namespace synapsys::network {

namespace {
    /** @brief Previews asked for in one request, the most the server takes. */
    constexpr int kPreviewBatch = 24;

    /** @brief The largest preview kept, as the server fetches them. */
    constexpr qsizetype kMaxPreviewBytes = 3 * 1024 * 1024;

    /** @brief Widest and tallest a preview may be: a tile is never larger. */
    constexpr int kMaxPreviewCanvas = 640;
}

GifService::GifService(SocketManager* socket, QObject* parent)
    : QObject(parent), socket_(socket) {
    previews_.setMaxCost(48 * 1024);
}

QString GifService::search(const QString& query, int page) {
    const QString ref = QStringLiteral("g%1").arg(++nextRef_);
    if (!socket_->sendRequest(MAGIC_GIF_SEARCH, { {"ref", ref}, {"q", query}, {"page", page} }))
        QMetaObject::invokeMethod(this, [this, ref] { emit searchFailed(ref, QStringLiteral("DISCONNECTED")); }, Qt::QueuedConnection);
    return ref;
}

void GifService::fetchPreviews(const QStringList& ids) {
    QStringList wanted;
    for (const QString& id : ids)
        if (!previews_.contains(id) && !previewsPending_.contains(id)) wanted << id;

    for (int i = 0; i < wanted.size(); i += kPreviewBatch) {
        const QStringList batch = wanted.mid(i, kPreviewBatch);
        if (!socket_->sendRequest(MAGIC_GIF_MEDIA, { {"ids", QJsonArray::fromStringList(batch)}, {"full", false} })) return;
        for (const QString& id : batch) previewsPending_.insert(id);
    }
}

void GifService::fetchFull(const QString& id) {
    if (fullPending_.contains(id)) return;

    if (!socket_->sendRequest(MAGIC_GIF_MEDIA, { {"ids", QJsonArray{ id }}, {"full", true} })) {
        QMetaObject::invokeMethod(this, [this, id] { emit fullFailed(id, QStringLiteral("DISCONNECTED")); }, Qt::QueuedConnection);
        return;
    }

    fullPending_.insert(id);
}

QByteArray GifService::preview(const QString& id) const {
    if (const QByteArray* bytes = previews_.object(id)) return *bytes;
    return {};
}

void GifService::setAvailable(bool available) {
    if (available_ == available) return;
    available_ = available;
    emit availabilityChanged();
}

void GifService::reset() {
    previewsPending_.clear();
    const QSet<QString> full = fullPending_;
    fullPending_.clear();
    for (const QString& id : full) emit fullFailed(id, QStringLiteral("DISCONNECTED"));
}

void GifService::handleFrame(quint32 magic, const QJsonObject& obj) {
    const QString error = obj["error"].toString();

    if (magic == MAGIC_GIF_SEARCH_RESPONSE) {
        const QString ref = obj["ref"].toString();
        if (!error.isEmpty()) {
            emit searchFailed(ref, error);
            return;
        }

        QVector<Result> results;
        for (const QJsonValue& v : obj["results"].toArray()) {
            const QJsonObject o = v.toObject();
            Result r;
            r.id = o["id"].toString();
            r.title = o["title"].toString();
            r.size = QSize(o["width"].toInt(), o["height"].toInt());
            r.previewSize = QSize(o["previewWidth"].toInt(), o["previewHeight"].toInt());
            r.bytes = o["size"].toInteger();
            if (!r.id.isEmpty() && !r.size.isEmpty() && !r.previewSize.isEmpty()) results.append(r);
        }

        emit resultsReady(ref, obj["page"].toInt(1), obj["hasNext"].toBool(), results);
        return;
    }

    if (magic == MAGIC_GIF_MEDIA_RESPONSE) {
        const QString id = obj["id"].toString();
        const bool full = obj["full"].toBool();
        const QByteArray data = QByteArray::fromBase64(obj["data"].toString().toLatin1());

        // Only GIFs are asked for, and only GIFs are taken: fetched from
        // elsewhere by the server, so held to the limits of any received
        // picture before a decoder sees them, a preview to a tile's size.
        const bool ok = error.isEmpty()
            && (full ? data.size() <= GifFavorites::kMaxFileBytes && PictureMovie::decodable(data, GifFavorites::kMaxCanvas)
                     : data.size() <= kMaxPreviewBytes && PictureMovie::decodable(data, kMaxPreviewCanvas));
        if (full) {
            if (!fullPending_.remove(id)) return;
            if (ok) emit fullReady(id, data);
            else emit fullFailed(id, error.isEmpty() ? QStringLiteral("PROVIDER_ERROR") : error);
            return;
        }

        previewsPending_.remove(id);
        if (!ok) return;
        previews_.insert(id, new QByteArray(data), static_cast<int>(std::max<qsizetype>(1, data.size() / 1024)));
        emit previewReady(id);
    }
}

}
