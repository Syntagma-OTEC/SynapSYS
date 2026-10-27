#include "ExpressionCatalog.h"
#include "src/theme/DisplayPrefs.h"

#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/utils/PictureMovie.h"

#include <QDateTime>
#include <algorithm>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>

namespace synapsys::utils {

namespace {
    /** @brief Animations running at once; the rest show their first frame. */
    constexpr int kMaxMovies = 24;
    /** @brief How long one runs after it was last drawn. */
    constexpr qint64 kIdleMs = 2500;
}

ExpressionCatalog& ExpressionCatalog::instance() {
    static ExpressionCatalog catalog;
    return catalog;
}

ExpressionCatalog::ExpressionCatalog() {
    sweep_ = new QTimer(this);
    sweep_->setInterval(1000);
    connect(sweep_, &QTimer::timeout, this, &ExpressionCatalog::sweep);
}

qint64 ExpressionCatalog::now() const {
    return QDateTime::currentMSecsSinceEpoch();
}

void ExpressionCatalog::setAll(const QJsonArray& expressions) {
    // Each one once, and only so many: every lookup and every picture asked
    // for walks this list, so its length is the server's to choose no longer.
    QVector<Expression> fresh;
    QSet<quint64> ids;
    QSet<QString> hashes;
    for (const QJsonValue& v : expressions) {
        if (fresh.size() >= kMaxExpressions) break;

        const auto e = Expression::fromJson(v.toObject());
        if (!e || ids.contains(e->id)) continue;
        fresh.append(*e);
        ids.insert(e->id);
        hashes.insert(e->hash);
    }

    all_ = fresh;
    ++generation_;
    reindex();

    // Pictures nobody names any more are let go.
    for (auto it = stills_.begin(); it != stills_.end();) it = hashes.contains(it.key()) ? std::next(it) : stills_.erase(it);
    for (auto it = visible_.begin(); it != visible_.end();) it = hashes.contains(it.key()) ? std::next(it) : visible_.erase(it);
    for (auto it = movies_.begin(); it != movies_.end();) {
        if (hashes.contains(it.key())) { ++it; continue; }
        delete it->movie;
        it = movies_.erase(it);
    }

    scaled_.clear();
    emit changed();

    const QStringList missing = missingPictures();
    if (!missing.isEmpty()) emit picturesNeeded(missing);
    emit framesAdvanced();
}

void ExpressionCatalog::clear() {
    all_.clear();
    reindex();
    ++generation_;
    stills_.clear();
    visible_.clear();
    for (Movie& m : movies_) delete m.movie;
    movies_.clear();
    scaled_.clear();
    sweep_->stop();
    emit changed();
}

QVector<ExpressionCatalog::Expression> ExpressionCatalog::ofKind(Kind kind) const {
    QVector<Expression> out;
    for (const Expression& e : all_)
        if (e.kind == kind) out.append(e);
    return out;
}

void ExpressionCatalog::reindex() {
    indexById_.clear();
    emojiByName_.clear();
    indexById_.reserve(all_.size());
    for (int i = 0; i < all_.size(); ++i) {
        indexById_.insert(all_[i].id, i);
        // The first of a name wins, as a walk from the oldest would find it.
        if (all_[i].kind == Kind::Emoji && !emojiByName_.contains(all_[i].name.toLower())) emojiByName_.insert(all_[i].name.toLower(), i);
    }
}

const ExpressionCatalog::Expression* ExpressionCatalog::byId(quint64 id) const {
    const auto it = indexById_.constFind(id);
    return it == indexById_.constEnd() ? nullptr : &all_.at(*it);
}

const ExpressionCatalog::Expression* ExpressionCatalog::emojiNamed(const QString& name) const {
    const auto it = emojiByName_.constFind(name.toLower());
    return it == emojiByName_.constEnd() ? nullptr : &all_.at(*it);
}

QString ExpressionCatalog::withTokens(const QString& typed) const {
    static const QRegularExpression named(QStringLiteral(":([A-Za-z0-9_]{2,32}):"));
    // Between backticks is code: every other piece is left as it is.
    QStringList pieces = typed.split(QLatin1Char('`'));
    for (int i = 0; i < pieces.size(); i += 2) {
        QString out;
        int last = 0;

        for (auto it = named.globalMatch(pieces[i]); it.hasNext();) {
            const auto m = it.next();
            out += QStringView(pieces[i]).mid(last, m.capturedStart(0) - last);
            const auto e = emojiNamed(m.captured(1));
            out += e ? synapsys::model::expressions::emojiToken(e->id, e->name) : m.captured(0);
            last = static_cast<int>(m.capturedEnd(0));
        }
        out += QStringView(pieces[i]).mid(last);
        pieces[i] = out;
    }
    return pieces.join(QLatin1Char('`'));
}

QString ExpressionCatalog::withNames(const QString& body) {
    QString out = body;
    out.replace(synapsys::model::expressions::emojiTokenPattern(), QStringLiteral(":\\2:"));
    return out;
}

QStringList ExpressionCatalog::missingPictures() const {
    QStringList out;
    QSet<QString> seen;
    for (const Expression& e : all_) {
        if (seen.contains(e.hash)) continue;
        seen.insert(e.hash);
        // Asked of the disk only: reading and hashing every picture here filled
        // the shared memory budget with emoji nobody had drawn yet.
        if (!AvatarStore::instance().holds(e.hash)) out << e.hash;
    }
    return out;
}

void ExpressionCatalog::picturesStored() {
    if (all_.isEmpty()) return;
    // A sticker's box follows its picture's shape, which is known only now.
    emit changed();
    emit framesAdvanced();
}

QImage ExpressionCatalog::frameOf(const Expression& e) {
    // With reduce motion on, the first frame, unless what draws it is under the pointer.
    if (e.animated && !synapsys::theme::DisplayPrefs::frozen()) {
        auto it = movies_.find(e.hash);
        if (it == movies_.end() && movies_.size() < kMaxMovies) {
            const QByteArray bytes = QByteArray::fromBase64(AvatarStore::instance().get(e.hash).toLatin1());
            if (!bytes.isEmpty() && PictureMovie::playable(bytes)) {
                auto* movie = new PictureMovie(bytes, this);
                connect(movie, &PictureMovie::frameChanged, this, &ExpressionCatalog::framesAdvanced);
                movie->start();
                it = movies_.insert(e.hash, Movie{ movie, now() });
                if (!sweep_->isActive()) sweep_->start();
            }
        }

        if (it != movies_.end()) {
            it->lastShownMs = now();
            it->movie->start();
            const QImage frame = it->movie->currentImage();
            if (!frame.isNull()) return frame;
        }
    }

    auto still = stills_.constFind(e.hash);
    if (still != stills_.constEnd()) return *still;

    const QString base64 = AvatarStore::instance().get(e.hash);
    if (base64.isEmpty()) return {};

    // The first frame, for a still or for an animation that cannot run now.
    const QImage image = AvatarCache::decodeUntrusted(QByteArray::fromBase64(base64.toLatin1()));
    if (!image.isNull()) stills_.insert(e.hash, image);
    return image;
}

QRect ExpressionCatalog::visibleRect(const Expression& e, const QImage& frame) {
    if (e.animated) return frame.rect();
    if (auto it = visible_.constFind(e.hash); it != visible_.constEnd()) return *it;

    // The rows and columns with anything showing in them; all of it if none has.
    const QImage argb = frame.convertToFormat(QImage::Format_ARGB32);
    int top = argb.height(), bottom = -1, left = argb.width(), right = -1;
    for (int y = 0; y < argb.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            if (qAlpha(line[x]) <= 8) continue;
            top = std::min(top, y); bottom = std::max(bottom, y);
            left = std::min(left, x); right = std::max(right, x);
        }
    }

    const QRect visible = bottom < 0 ? argb.rect() : QRect(QPoint(left, top), QPoint(right, bottom));
    visible_.insert(e.hash, visible);
    return visible;
}

QSize ExpressionCatalog::visibleSize(quint64 id) {
    const auto e = byId(id);
    if (!e) return {};

    const QImage frame = frameOf(*e);
    return frame.isNull() ? QSize() : visibleRect(*e, frame).size();
}

QPixmap ExpressionCatalog::picture(quint64 id, int edge, qreal ratio, bool trimmed) {
    const auto e = byId(id);
    if (!e || edge <= 0) return {};
    QImage frame = frameOf(*e);
    if (frame.isNull()) return {};
    if (trimmed) frame = frame.copy(visibleRect(*e, frame));

    const bool moving = movies_.contains(e->hash);
    const QString key = e->hash + QLatin1Char('|') + QString::number(edge) + QLatin1Char('|') + QString::number(ratio)
                      + (trimmed ? QStringLiteral("|t") : QString());
    if (!moving) {
        if (auto it = scaled_.constFind(key); it != scaled_.constEnd()) return *it;
    }

    const QSize target = QSize(edge, edge) * ratio;
    QPixmap pm = QPixmap::fromImage(frame.size().width() > target.width() || frame.size().height() > target.height()
                                        ? frame.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                        : frame);
    pm.setDevicePixelRatio(ratio);
    if (!moving) scaled_.insert(key, pm);
    return pm;
}

void ExpressionCatalog::sweep() {
    const qint64 t = now();
    for (auto it = movies_.begin(); it != movies_.end();) {
        if (t - it->lastShownMs < kIdleMs) { ++it; continue; }
        delete it->movie;
        it = movies_.erase(it);
    }

    if (movies_.isEmpty()) sweep_->stop();
}

}
