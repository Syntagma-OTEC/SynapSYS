#include "AttachmentImages.h"
#include "src/theme/DisplayPrefs.h"

#include "src/network/AttachmentTransfer.h"
#include "src/utils/AppPaths.h"
#include "src/utils/AttachmentCrypto.h"
#include "src/utils/AttachmentFiles.h"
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
#include <QThreadPool>
#include <QtConcurrent>
#include <algorithm>

namespace synapsys::utils {

namespace {
    /** @brief Disk budget for channel files; DM files are not counted, they are not a cache. */
    constexpr qint64 kCacheBytes = 512ll * 1024 * 1024;

    /** @brief Animations playing at once, the oldest stopped first. */
    constexpr int kMaxMovies = 12;

    /**
     * @brief Memory the playing animations may hold together, the oldest stopped first.
     *
     * Counted as each one's file plus a decoded frame at its full size and at
     * the size drawn: a frame is decoded whole before it is scaled.
     */
    constexpr qint64 kMaxMovieBytes = 160ll * 1024 * 1024;

    /** @brief Most tokens with different keys waited on for one id; more is someone trying keys. */
    constexpr int kMaxWaitingPerId = 4;

    /** @brief How long an animation plays on after it was last drawn. */
    constexpr qint64 kMovieIdleMs = 1500;

    /**
     * @brief Widest and tallest a picture may be to move in the list.
     *
     * Each frame is decoded at full size on this thread before it is scaled
     * down; a few pictures of several million pixels each, playing at once,
     * held the window. Larger ones are shown still (the viewer plays them).
     */
    constexpr int kMaxListAnimationEdge = 1024;

    /** @brief Most pixels a picture may have to move in the list; see kMaxListAnimationEdge. */
    constexpr qint64 kMaxListAnimationPixels = 1024LL * 1024;

    /** @brief Whether a picture is animated and small enough to play in the list. */
    bool animatesInList(const QByteArray& file, const QString& type) {
        if (!ImagePrep::isAnimated(file, type)) return false;
        const QSize canvas = ImagePrep::imageSize(file, type);
        return canvas.isValid() && canvas.width() <= kMaxListAnimationEdge && canvas.height() <= kMaxListAnimationEdge
            && qint64(canvas.width()) * canvas.height() <= kMaxListAnimationPixels;
    }

    QString pixKey(const QString& id, const QSize& size) {
        return id + QLatin1Char('@') + QString::number(size.width()) + QLatin1Char('x') + QString::number(size.height());
    }

    qreal pixelRatio() { return qGuiApp ? qGuiApp->devicePixelRatio() : 1.0; }

    int kib(qint64 bytes) { return static_cast<int>(std::max<qint64>(1, bytes / 1024)); }

    bool writeFile(const QString& path, const QByteArray& bytes) {
        makePrivateDir(QFileInfo(path).absolutePath());
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return false;
        f.write(bytes);
        if (!f.commit()) return false;
        makePrivateFile(path);
        return true;
    }

    /** @brief What opening a sealed file produced. */
    struct Opened {
        QByteArray file;
        bool animated = false;
        bool ok = false;
    };

    /**
     * @brief Where received pictures are opened and decoded, two at a time.
     *
     * A picture within the limits can still take a couple of gigabytes to
     * decode at full size; on the shared pool, a channel of them would take
     * every core and that much memory per core at once.
     */
    QThreadPool* decodePool() {
        static QThreadPool pool;
        static const bool sized = (pool.setMaxThreadCount(2), true);
        Q_UNUSED(sized)
        return &pool;
    }

    Opened openBlob(const QByteArray& blob, const MessageMarkup::Attachment& a) {
        Opened out;
        out.file = crypto::AttachmentCrypto::open(blob, a.key);
        // Opened and still not trusted: it has to be the type its message says,
        // and decodable within the limits, before anything shows it.
        out.ok = !out.file.isEmpty() && !ImagePrep::decode(out.file, a.type, QSize(64, 64)).isNull();
        if (out.ok) out.animated = animatesInList(out.file, a.type);
        else out.file.clear();
        return out;
    }
}

namespace {
    /** @brief Whether the sealed file stored at @p path opens under @p key. */
    bool storedOpensUnder(const QString& path, const QByteArray& key) {
        if (path.isEmpty()) return false;

        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return false;
        QByteArray file = crypto::AttachmentCrypto::open(f.readAll(), key);
        const bool opens = !file.isEmpty();
        file.fill('\0');
        return opens;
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

QString AttachmentImages::slotOf(const Attachment& a) {
    return a.id + QLatin1Char('#') + QString::fromLatin1(a.key.toHex());
}

bool AttachmentImages::foreignKey(const Attachment& a) const {
    const auto it = verifiedKey_.constFind(a.id);
    return it != verifiedKey_.constEnd() && *it != a.key;
}

void AttachmentImages::fail(const Attachment& a, bool permanent) {
    failed_.insert(slotOf(a), permanent);
}

QString AttachmentImages::cachedPath(const QString& id) const {
    const QString path = pathFor(id, false);
    return !path.isEmpty() && QFile::exists(path) ? path : QString();
}

QString AttachmentImages::pathFor(const QString& id, bool dm) const {
    if (noteIds_.contains(id)) return noteFilesDir() + QLatin1Char('/') + id;
    const QString root = appDataDir() + QStringLiteral("/attachments/");
    if (dm) return dmAccount_.isEmpty() ? QString() : root + QStringLiteral("dm/") + dmAccount_ + QLatin1Char('/') + id;
    return root + QStringLiteral("cache/") + id;
}

AttachmentImages::Frame AttachmentImages::frameFor(const Attachment& a, const QSize& size, bool dm, bool still) {
    Frame frame;
    if (a.id.isEmpty() || size.isEmpty()) return frame;

    // Another key already opened this id: this token is not that file.
    if (foreignKey(a)) {
        frame.state = State::Failed;
        return frame;
    }
    if (dm) dmIds_.insert(a.id);

    // With reduce motion on, the first frame, unless what draws it is under the pointer; a thumbnail's always.
    const bool frozen = still || synapsys::theme::DisplayPrefs::frozen();
    if (auto it = movies_.find(a.id); !frozen && it != movies_.end()) {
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
        if (!frozen && animated_.value(a.id) && files_.object(a.id)) startMovie(a, size);
        return frame;
    }

    if (failed_.contains(slotOf(a))) {
        frame.state = State::Failed;
        return frame;
    }

    if (files_.object(a.id)) decode(a, size);
    else load(a);
    return frame;
}

QByteArray AttachmentImages::fileFor(const Attachment& a) {
    if (a.id.isEmpty() || foreignKey(a)) return {};
    if (QByteArray* f = files_.object(a.id)) return *f;
    if (!failed_.contains(slotOf(a))) load(a);
    return {};
}

void AttachmentImages::load(const Attachment& a) {
    const QString slot = slotOf(a);
    if (loading_.contains(slot)) return;
    loading_.insert(slot);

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

        // A note's is here or nowhere: no server has it.
        if (noteIds_.contains(a.id)) {
            loading_.remove(slotOf(a));
            fail(a, true);
            emit changed(a.id);
            return;
        }

        if (transfer_ && waiting_.count(a.id) < kMaxWaitingPerId) {
            waiting_.insert(a.id, a);
            transfer_->fetch(a.id);
        } else {
            loading_.remove(slotOf(a));
            // Without a connection it may come right later; with one, it will not.
            fail(a, transfer_ != nullptr);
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
    // Every token that waited for this id tries its own key; at most one opens it.
    const QList<Attachment> waiting = waiting_.values(id);
    waiting_.remove(id);
    for (const Attachment& a : waiting) open(a, blob, true);
}

void AttachmentImages::onFetchFailed(const QString& id, const QString& error) {
    if (dmIds_.contains(id)) AttachmentFiles::instance().recountDm();
    const QList<Attachment> waiting = waiting_.values(id);
    waiting_.remove(id);

    bool any = false;
    for (const Attachment& a : waiting) {
        if (!loading_.remove(slotOf(a))) continue;
        // Lost with the connection, or a hub's host away (protocol 66): tried again once it is back.
        fail(a, error != QLatin1String("DISCONNECTED") && error != QLatin1String("HOST_OFFLINE"));
        if (error == QLatin1String("HOST_OFFLINE")) hostAway_.insert(slotOf(a));
        else hostAway_.remove(slotOf(a));
        any = true;
    }

    if (any) emit changed(id);
}

void AttachmentImages::open(const Attachment& a, const QByteArray& blob, bool fromServer) {
    const bool dm = dmIds_.contains(a.id);
    // Written down only when it came from the server and opened: a file read
    // from disk is already there, and one that does not open is not kept.
    // Never over a file another key is known to open: that one is somebody's.
    QString keepAt;
    if (fromServer && !foreignKey(a) && !(dm && ephemeralIds_.contains(a.id))) keepAt = pathFor(a.id, dm);

    auto* watcher = new QFutureWatcher<Opened>(this);
    connect(watcher, &QFutureWatcher<Opened>::finished, this, [this, watcher, a, dm, fromServer, keepAt]() {
        const Opened opened = watcher->result();
        watcher->deleteLater();
        const QString slot = slotOf(a);
        loading_.remove(slot);

        // Opened while another token was being tried: that key already won.
        if (opened.ok && foreignKey(a)) {
            fail(a, true);
            emit changed(a.id);
            return;
        }

        // The server's copy of a DM file goes once this client has one. Not
        // while there is nowhere to keep it, and not because one token's key
        // failed: the next token may hold the right one, and the server's
        // may be the only copy there is.
        const bool kept = !keepAt.isEmpty() || ephemeralIds_.contains(a.id);
        if (fromServer && dm && transfer_ && kept && opened.ok) transfer_->release(a.id);

        if (!opened.ok) {
            // Not kept, so not counted against the DM budget either.
            if (dm) AttachmentFiles::instance().recountDm();

            // What is on disk stays; maybe the server has a copy this key opens.
            if (!fromServer && transfer_ && waiting_.count(a.id) < kMaxWaitingPerId) {
                loading_.insert(slot);
                waiting_.insert(a.id, a);
                transfer_->fetch(a.id);
                return;
            }
            fail(a, true);
        } else {
            verifiedKey_.insert(a.id, a.key);
            files_.insert(a.id, new QByteArray(opened.file), kib(opened.file.size()));
            animated_.insert(a.id, opened.animated);
            if (!keepAt.isEmpty() && !dm && ++writesSincePrune_ >= 20) pruneCache();
        }
        emit changed(a.id);
    });
    watcher->setFuture(QtConcurrent::run(decodePool(), [blob, a, keepAt]() {
        Opened opened = openBlob(blob, a);
        // Written only once opened, over whatever was there: a stored file is
        // replaced by one known to be right, never deleted for failing a key.
        if (opened.ok && !keepAt.isEmpty()) writeFile(keepAt, blob);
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
            fail(a, true);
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
    watcher->setFuture(QtConcurrent::run(decodePool(), [bytes, type, bound]() {
        QImage img = ImagePrep::decode(bytes, type, bound);

        // Exactly the size asked for: the caller crops a covering image itself.
        if (!img.isNull() && img.size() != bound)
            img = img.scaled(bound, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        return img;
    }));
}

void AttachmentImages::dropMovie(QHash<QString, Movie>::iterator it) {
    it->movie->stop();
    it->movie->deleteLater();
    it->buffer->deleteLater();
    movieBytes_ -= it->cost;
    movies_.erase(it);
}

AttachmentImages::Movie& AttachmentImages::startMovie(const Attachment& a, const QSize& size) {
    auto it = movies_.find(a.id);
    if (it != movies_.end()) return *it;

    // What this one will hold: its file, and a frame at full size and at the
    // size drawn. The oldest go until it fits among the rest.
    const QByteArray& file = *files_.object(a.id);
    const QSize full = ImagePrep::imageSize(file, a.type);
    const QSize drawn = size * pixelRatio();
    const qint64 cost = file.size() + 4 * (qint64(std::max(0, full.width())) * std::max(0, full.height())
                                           + qint64(drawn.width()) * drawn.height());

    while (!movies_.isEmpty() && (movies_.size() >= kMaxMovies || movieBytes_ + cost > kMaxMovieBytes)) {
        dropMovie(std::min_element(movies_.begin(), movies_.end(),
            [](const Movie& x, const Movie& y) { return x.lastShownMs < y.lastShownMs; }));
    }

    Movie m;
    m.cost = cost;
    movieBytes_ += cost;
    m.bytes = file;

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
    QStringList idle;
    for (auto it = movies_.cbegin(); it != movies_.cend(); ++it)
        if (now - it->lastShownMs > kMovieIdleMs) idle << it.key();

    for (const QString& id : idle)
        if (auto it = movies_.find(id); it != movies_.end()) dropMovie(it);

    if (movies_.isEmpty()) sweep_.stop();
}

void AttachmentImages::addOwn(const Attachment& a, const QByteArray& blob, const QByteArray& file, bool dm, bool persist) {
    // An id the server handed out that is already another picture's here:
    // that one stays, in memory and on disk. It may be the only copy.
    if (foreignKey(a)) return;
    const QString path = (dm && !persist) ? QString() : pathFor(a.id, dm);
    if (!path.isEmpty() && QFile::exists(path) && !verifiedKey_.contains(a.id)) return;

    verifiedKey_.insert(a.id, a.key);
    if (dm) dmIds_.insert(a.id);
    if (dm && !persist) ephemeralIds_.insert(a.id);
    files_.insert(a.id, new QByteArray(file), kib(file.size()));
    animated_.insert(a.id, animatesInList(file, a.type));

    if (path.isEmpty()) return;
    (void)QtConcurrent::run([path, blob]() { writeFile(path, blob); });
}

void AttachmentImages::collect(const Attachment& a, bool persist) {
    if (a.id.isEmpty() || foreignKey(a)) return;
    dmIds_.insert(a.id);
    if (!persist) ephemeralIds_.insert(a.id);

    // Within the same budget as files: past it, a picture is fetched when it
    // is shown, not because it came.
    if (!files_.object(a.id) && AttachmentFiles::instance().mayCollectDm(a.bytes)) load(a);
}

void AttachmentImages::forget(const QVector<Attachment>& attachments, bool release) {
    AttachmentFiles::instance().recountDm();
    for (const Attachment& a : attachments) {
        // Only the copies of the file this message's key opens: a message
        // naming someone else's id cannot take that file away.
        if (foreignKey(a)) continue;

        if (release && transfer_) transfer_->release(a.id);

        // And only one this key is known to open: by now, or by opening what
        // is stored. A token that merely names an id, with a key of its own,
        // deletes nothing that is somebody else's.
        const QString path = pathFor(a.id, true);
        if (verifiedKey_.value(a.id) != a.key && !storedOpensUnder(path, a.key)) continue;

        files_.remove(a.id);
        verifiedKey_.remove(a.id);
        if (auto it = movies_.find(a.id); it != movies_.end()) dropMovie(it);

        if (!path.isEmpty()) QFile::remove(path);
    }
}

void AttachmentImages::clear() {
    for (Movie& m : movies_) {
        m.movie->deleteLater();
        m.buffer->deleteLater();
    }

    movies_.clear();
    movieBytes_ = 0;

    files_.clear();
    pixmaps_.clear();
    verifiedKey_.clear();
    waiting_.clear();
    animated_.clear();
    failed_.clear();
    loading_.clear();
    dmIds_.clear();
    noteIds_.clear();
    ephemeralIds_.clear();
    dmAccount_.clear();
}

void AttachmentImages::retryTransient() {
    for (auto it = failed_.begin(); it != failed_.end();) {
        if (!it.value()) {
            // The slot is the id, '#', then the key in hex, which holds no '#'.
            const QString id = it.key().left(it.key().lastIndexOf(QLatin1Char('#')));
            hostAway_.remove(it.key());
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
