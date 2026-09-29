#include "AttachmentImages.h"

#include "src/network/AttachmentTransfer.h"
#include "src/utils/AppPaths.h"
#include "src/utils/AttachmentCrypto.h"
#include "src/utils/ImagePrep.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QMovie>
#include <QSaveFile>
#include <QtConcurrent>
#include <algorithm>

namespace synapsys::utils {

namespace {
    /** @brief Disk budget for channel files; DM files are not counted, they are not a cache. */
    constexpr qint64 kCacheBytes = 512ll * 1024 * 1024;

    /** @brief Animations playing at once, the oldest stopped first. */
    constexpr int kMaxMovies = 12;

    /** @brief How long an animation plays on after it was last drawn. */
    constexpr qint64 kMovieIdleMs = 1500;

    QString pixKey(const QString& id, const QSize& size) {
        return id + QLatin1Char('@') + QString::number(size.width()) + QLatin1Char('x') + QString::number(size.height());
    }

    qreal pixelRatio() { return qGuiApp ? qGuiApp->devicePixelRatio() : 1.0; }

    int kib(qint64 bytes) { return static_cast<int>(std::max<qint64>(1, bytes / 1024)); }

    bool writeFile(const QString& path, const QByteArray& bytes) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return false;
        f.write(bytes);
        return f.commit();
    }

    /** @brief What opening a sealed file produced. */
    struct Opened {
        QByteArray file;
        bool animated = false;
        bool ok = false;
    };

    Opened openBlob(const QByteArray& blob, const MessageMarkup::Attachment& a) {
        Opened out;
        out.file = crypto::AttachmentCrypto::open(blob, a.key);
        // Opened and still not trusted: it has to be the type its message says,
        // and decodable within the limits, before anything shows it.
        out.ok = !out.file.isEmpty() && !ImagePrep::decode(out.file, a.type, QSize(64, 64)).isNull();
        if (out.ok) out.animated = ImagePrep::isAnimated(out.file, a.type);
        else out.file.clear();
        return out;
    }
}

AttachmentImages& AttachmentImages::instance() {
    static AttachmentImages images;
    return images;
}

AttachmentImages::AttachmentImages() {
    files_.setMaxCost(128 * 1024);
    pixmaps_.setMaxCost(96 * 1024);
    sweep_.setInterval(1000);
    connect(&sweep_, &QTimer::timeout, this, &AttachmentImages::sweepMovies);
}

void AttachmentImages::setTransfer(network::AttachmentTransfer* transfer) {
    if (transfer_ == transfer) return;
    if (transfer_) disconnect(transfer_, nullptr, this, nullptr);
    transfer_ = transfer;
    if (!transfer_) return;
    connect(transfer_, &network::AttachmentTransfer::fetchFinished, this, &AttachmentImages::onFetched);
    connect(transfer_, &network::AttachmentTransfer::fetchFailed, this, &AttachmentImages::onFetchFailed);
}

void AttachmentImages::setDmAccount(const QString& accountId) {
    dmAccount_ = accountId;
}

QString AttachmentImages::pathFor(const QString& id, bool dm) const {
    const QString root = appDataDir() + QStringLiteral("/attachments/");
    if (dm) return dmAccount_.isEmpty() ? QString() : root + QStringLiteral("dm/") + dmAccount_ + QLatin1Char('/') + id;
    return root + QStringLiteral("cache/") + id;
}

AttachmentImages::Frame AttachmentImages::frameFor(const Attachment& a, const QSize& size, bool dm) {
    Frame frame;
    if (a.id.isEmpty() || size.isEmpty()) return frame;
    known_.insert(a.id, a);
    if (dm) dmIds_.insert(a.id);

    if (auto it = movies_.find(a.id); it != movies_.end()) {
        it->lastShownMs = QDateTime::currentMSecsSinceEpoch();
        if (it->size != size) {
            it->size = size;
            it->movie->setScaledSize(size * pixelRatio());
        }
        QPixmap pm = it->movie->currentPixmap();
        if (!pm.isNull()) {
            pm.setDevicePixelRatio(pixelRatio());
            frame.state = State::Ready;
            frame.pixmap = pm;
            return frame;
        }
    }

    if (QPixmap* pm = pixmaps_.object(pixKey(a.id, size))) {
        frame.state = State::Ready;
        frame.pixmap = *pm;
        // Shown still while the animation, if any, gets going.
        if (animated_.value(a.id) && files_.object(a.id)) startMovie(a, size);
        return frame;
    }

    if (failed_.contains(a.id)) {
        frame.state = State::Failed;
        return frame;
    }

    if (files_.object(a.id)) decode(a, size);
    else load(a);
    return frame;
}

QByteArray AttachmentImages::fileFor(const Attachment& a) {
    known_.insert(a.id, a);
    if (QByteArray* f = files_.object(a.id)) return *f;
    if (!failed_.contains(a.id)) load(a);
    return {};
}

void AttachmentImages::load(const Attachment& a) {
    if (loading_.contains(a.id)) return;
    loading_.insert(a.id);

    const bool dm = dmIds_.contains(a.id);
    const QString path = pathFor(a.id, dm);
    const QString cachePath = pathFor(a.id, false);

    auto* watcher = new QFutureWatcher<QByteArray>(this);
    connect(watcher, &QFutureWatcher<QByteArray>::finished, this, [this, watcher, a]() {
        const QByteArray blob = watcher->result();
        watcher->deleteLater();
        if (!blob.isEmpty()) {
            open(a, blob, false);
            return;
        }
        if (transfer_) {
            transfer_->fetch(a.id);
        } else {
            loading_.remove(a.id);
            failed_.insert(a.id, false);
            emit changed(a.id);
        }
    });
    watcher->setFuture(QtConcurrent::run([path, cachePath]() {
        // A DM file that was once seen as a channel one, or the other way
        // round, is still the same sealed blob; either place will do.
        for (const QString& p : { path, cachePath }) {
            if (p.isEmpty()) continue;
            QFile f(p);
            if (f.open(QIODevice::ReadOnly)) return f.readAll();
        }
        return QByteArray();
    }));
}

void AttachmentImages::onFetched(const QString& id, const QByteArray& blob) {
    auto it = known_.constFind(id);
    if (it == known_.constEnd()) {
        loading_.remove(id);
        return;
    }
    open(*it, blob, true);
}

void AttachmentImages::onFetchFailed(const QString& id, const QString& error) {
    if (!loading_.remove(id)) return;
    failed_.insert(id, error != QLatin1String("DISCONNECTED"));
    emit changed(id);
}

void AttachmentImages::open(const Attachment& a, const QByteArray& blob, bool fromServer) {
    const bool dm = dmIds_.contains(a.id);
    // Written down only when it came from the server and opened: a file read
    // from disk is already there, and one that does not open is not kept.
    QString keepAt;
    if (fromServer && !(dm && ephemeralIds_.contains(a.id))) keepAt = pathFor(a.id, dm);
    const QString stalePath = fromServer ? QString() : pathFor(a.id, dm);

    auto* watcher = new QFutureWatcher<Opened>(this);
    connect(watcher, &QFutureWatcher<Opened>::finished, this, [this, watcher, a, dm, fromServer, keepAt]() {
        const Opened opened = watcher->result();
        watcher->deleteLater();
        loading_.remove(a.id);

        // The server's copy of a DM file goes once this client has one, or
        // once it is plain that what it holds is not the file. Not while
        // there is nowhere to keep it: then the server's is the only copy.
        const bool kept = !keepAt.isEmpty() || ephemeralIds_.contains(a.id);
        if (fromServer && dm && transfer_ && (kept || !opened.ok)) transfer_->release(a.id);

        if (!opened.ok) {
            failed_.insert(a.id, true);
        } else {
            files_.insert(a.id, new QByteArray(opened.file), kib(opened.file.size()));
            animated_.insert(a.id, opened.animated);
            if (!keepAt.isEmpty() && !dm && ++writesSincePrune_ >= 20) pruneCache();
        }
        emit changed(a.id);
    });
    watcher->setFuture(QtConcurrent::run([blob, a, keepAt, stalePath]() {
        Opened opened = openBlob(blob, a);
        if (opened.ok && !keepAt.isEmpty()) writeFile(keepAt, blob);
        if (!opened.ok && !stalePath.isEmpty()) QFile::remove(stalePath);
        return opened;
    }));
}

void AttachmentImages::decode(const Attachment& a, const QSize& size) {
    const QString key = pixKey(a.id, size);
    if (decoding_.contains(key)) return;
    QByteArray* file = files_.object(a.id);
    if (!file) return;
    decoding_.insert(key);

    const qreal ratio = pixelRatio();
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, a, key, ratio]() {
        QImage img = watcher->result();
        watcher->deleteLater();
        decoding_.remove(key);
        if (img.isNull()) {
            failed_.insert(a.id, true);
        } else {
            QPixmap pm = QPixmap::fromImage(img);
            pm.setDevicePixelRatio(ratio);
            pixmaps_.insert(key, new QPixmap(pm), kib(qint64(pm.width()) * pm.height() * 4));
        }
        emit changed(a.id);
    });
    const QByteArray bytes = *file;
    const QString type = a.type;
    const QSize bound = size * ratio;
    watcher->setFuture(QtConcurrent::run([bytes, type, bound]() {
        QImage img = ImagePrep::decode(bytes, type, bound);
        // Exactly the size asked for: the caller crops a covering image itself.
        if (!img.isNull() && img.size() != bound)
            img = img.scaled(bound, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        return img;
    }));
}

AttachmentImages::Movie& AttachmentImages::startMovie(const Attachment& a, const QSize& size) {
    auto it = movies_.find(a.id);
    if (it != movies_.end()) return *it;

    if (movies_.size() >= kMaxMovies) {
        auto oldest = std::min_element(movies_.begin(), movies_.end(),
            [](const Movie& x, const Movie& y) { return x.lastShownMs < y.lastShownMs; });
        oldest->movie->deleteLater();
        oldest->buffer->deleteLater();
        movies_.erase(oldest);
    }

    Movie m;
    m.bytes = *files_.object(a.id);
    m.buffer = new QBuffer(this);
    m.buffer->setData(m.bytes);
    m.buffer->open(QIODevice::ReadOnly);
    m.movie = new QMovie(m.buffer, a.type.toLatin1(), this);
    m.movie->setCacheMode(QMovie::CacheNone);
    m.movie->setScaledSize(size * pixelRatio());
    m.size = size;
    m.lastShownMs = QDateTime::currentMSecsSinceEpoch();
    const QString id = a.id;
    connect(m.movie, &QMovie::frameChanged, this, [this, id] { emit changed(id); });
    m.movie->start();
    if (!sweep_.isActive()) sweep_.start();
    return *movies_.insert(a.id, m);
}

void AttachmentImages::sweepMovies() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = movies_.begin(); it != movies_.end();) {
        if (now - it->lastShownMs > kMovieIdleMs) {
            it->movie->stop();
            it->movie->deleteLater();
            it->buffer->deleteLater();
            it = movies_.erase(it);
        } else {
            ++it;
        }
    }
    if (movies_.isEmpty()) sweep_.stop();
}

void AttachmentImages::addOwn(const Attachment& a, const QByteArray& blob, const QByteArray& file, bool dm, bool persist) {
    known_.insert(a.id, a);
    if (dm) dmIds_.insert(a.id);
    if (dm && !persist) ephemeralIds_.insert(a.id);
    files_.insert(a.id, new QByteArray(file), kib(file.size()));
    animated_.insert(a.id, ImagePrep::isAnimated(file, a.type));

    if (dm && !persist) return;
    const QString path = pathFor(a.id, dm);
    if (path.isEmpty()) return;
    (void)QtConcurrent::run([path, blob]() { writeFile(path, blob); });
}

void AttachmentImages::collect(const Attachment& a, bool persist) {
    known_.insert(a.id, a);
    dmIds_.insert(a.id);
    if (!persist) ephemeralIds_.insert(a.id);
    if (!files_.object(a.id)) load(a);
}

void AttachmentImages::forget(const QVector<Attachment>& attachments, bool release) {
    for (const Attachment& a : attachments) {
        if (release && transfer_) transfer_->release(a.id);
        files_.remove(a.id);
        if (auto it = movies_.find(a.id); it != movies_.end()) {
            it->movie->deleteLater();
            it->buffer->deleteLater();
            movies_.erase(it);
        }
        const QString path = pathFor(a.id, true);
        if (!path.isEmpty()) QFile::remove(path);
    }
}

void AttachmentImages::clear() {
    for (Movie& m : movies_) {
        m.movie->deleteLater();
        m.buffer->deleteLater();
    }
    movies_.clear();
    files_.clear();
    pixmaps_.clear();
    known_.clear();
    animated_.clear();
    failed_.clear();
    loading_.clear();
    dmIds_.clear();
    ephemeralIds_.clear();
    dmAccount_.clear();
}

void AttachmentImages::retryTransient() {
    for (auto it = failed_.begin(); it != failed_.end();) {
        if (!it.value()) {
            const QString id = it.key();
            it = failed_.erase(it);
            emit changed(id);
        } else {
            ++it;
        }
    }
}

void AttachmentImages::pruneCache() {
    writesSincePrune_ = 0;
    const QString dir = appDataDir() + QStringLiteral("/attachments/cache");
    (void)QtConcurrent::run([dir]() {
        QFileInfoList files = QDir(dir).entryInfoList(QDir::Files, QDir::Time | QDir::Reversed);
        qint64 total = 0;
        for (const QFileInfo& f : files) total += f.size();
        for (const QFileInfo& f : files) {
            if (total <= kCacheBytes) break;
            total -= f.size();
            QFile::remove(f.absoluteFilePath());
        }
    });
}

}
