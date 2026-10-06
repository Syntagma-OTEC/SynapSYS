#include "ExpressionCatalog.h"

#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/utils/PictureMovie.h"

#include <QDateTime>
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
    QVector<Expression> fresh;
    QSet<QString> hashes;
    for (const QJsonValue& v : expressions) {
        const auto e = Expression::fromJson(v.toObject());
        if (!e) continue;
        fresh.append(*e);
        hashes.insert(e->hash);
    }
    all_ = fresh;
    ++generation_;
    // Pictures nobody names any more are let go.
    for (auto it = stills_.begin(); it != stills_.end();) it = hashes.contains(it.key()) ? std::next(it) : stills_.erase(it);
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
    ++generation_;
    stills_.clear();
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

std::optional<ExpressionCatalog::Expression> ExpressionCatalog::byId(quint64 id) const {
    for (const Expression& e : all_)
        if (e.id == id) return e;
    return std::nullopt;
}

std::optional<ExpressionCatalog::Expression> ExpressionCatalog::emojiNamed(const QString& name) const {
    for (const Expression& e : all_)
        if (e.kind == Kind::Emoji && e.name.compare(name, Qt::CaseInsensitive) == 0) return e;
    return std::nullopt;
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
    for (const Expression& e : all_)
        if (AvatarStore::instance().get(e.hash).isEmpty() && !out.contains(e.hash)) out << e.hash;
    return out;
}

void ExpressionCatalog::picturesStored() {
    if (!all_.isEmpty()) emit framesAdvanced();
}

QImage ExpressionCatalog::frameOf(const Expression& e) {
    if (e.animated) {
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

QPixmap ExpressionCatalog::picture(quint64 id, int edge, qreal ratio) {
    const auto e = byId(id);
    if (!e || edge <= 0) return {};
    const QImage frame = frameOf(*e);
    if (frame.isNull()) return {};
    const bool moving = movies_.contains(e->hash);
    const QString key = e->hash + QLatin1Char('|') + QString::number(edge) + QLatin1Char('|') + QString::number(ratio);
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
