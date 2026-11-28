#include "Avatars.h"

#include "src/media/AvatarCache.h"

#include <QApplication>
#include <QCache>
#include <QPainter>

#include <cstdint>

namespace synapsys::ui::avatar {

namespace {
    /**
     * @brief The colors someone may be drawn on: as saturated as the theme's own, each dark enough
     *        for a white letter, none the accent red an owner's picture is.
     */
    const QColor kHues[] = {
        QColor(0x7f, 0x77, 0xdd), QColor(0x1d, 0x9e, 0x75), QColor(0xd8, 0x5a, 0x30), QColor(0xd4, 0x53, 0x7e),
        QColor(0x37, 0x8a, 0xdd), QColor(0xba, 0x75, 0x17), QColor(0x5b, 0x8c, 0x3a), QColor(0x8e, 0x5b, 0xd0),
        QColor(0x2f, 0x8f, 0x9d), QColor(0x6b, 0x7b, 0xd6), QColor(0xb0, 0x5f, 0xa8), QColor(0x4f, 0x7d, 0x9c),
    };

    /** @return The same number for the same name on every device and run, case aside: FNV-1a, mixed. */
    uint32_t stableHash(const QString& username) {
        uint32_t h = 2166136261u;
        for (const QChar c : username.toCaseFolded()) {
            h ^= c.unicode();
            h *= 16777619u;
        }
        h ^= h >> 16;
        h *= 0x85ebca6bu;
        h ^= h >> 13;
        return h;
    }

    /** @brief The pictures made so far, by name, size and ratio: two thousand of them at most. */
    QCache<QString, QPixmap>& made() {
        static QCache<QString, QPixmap> cache(2000);
        return cache;
    }
}

QColor colorFor(const QString& username) {
    return kHues[stableHash(username) % (sizeof(kHues) / sizeof(kHues[0]))];
}

QString initialOf(const QString& username) {
    // The first letter or digit, a whole character even outside the basic plane.
    for (qsizetype i = 0; i < username.size(); ++i) {
        char32_t c = username.at(i).unicode();
        const bool pair = QChar::isHighSurrogate(c) && i + 1 < username.size() && username.at(i + 1).isLowSurrogate();
        if (pair) c = QChar::surrogateToUcs4(username.at(i), username.at(i + 1));
        if (QChar::isLetterOrNumber(c)) return QString::fromUcs4(&c, 1).toUpper();
        if (pair) ++i;
    }
    return QStringLiteral("?");
}

QPixmap initials(const QString& username, int size, qreal ratio) {
    if (size <= 0) return {};
    if (ratio <= 0) ratio = qApp ? qApp->devicePixelRatio() : 1.0;

    const QString key = username + QLatin1Char('|') + QString::number(size) + QLatin1Char('|') + QString::number(ratio);
    if (const QPixmap* known = made().object(key)) return *known;

    QPixmap out(QSize(size, size) * ratio);
    out.setDevicePixelRatio(ratio);
    out.fill(Qt::transparent);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(colorFor(username));
    p.drawEllipse(QRectF(0, 0, size, size));

    // A mark that grows with the circle, not a size of text: the app's font, bold.
    QFont f = QApplication::font();
    f.setWeight(QFont::Bold);
    f.setPixelSize(std::max(6, size * 2 / 5));
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, initialOf(username));
    p.end();

    made().insert(key, new QPixmap(out), 1);
    return out;
}

QPixmap of(const QString& username, const QString& base64, int size, bool still, const QString& key) {
    if (!base64.isEmpty()) {
        const QPixmap picture = AvatarCache::instance().get(key.isEmpty() ? username : key, base64, size, still);
        if (!picture.isNull()) return picture;
    }
    return initials(username, size);
}

void paintCovered(QPainter* p, const QRect& box, const QPixmap& picture) {
    const QPixmap scaled = picture.scaled(box.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    p->drawPixmap(box, scaled, QRect((scaled.width() - box.width()) / 2, (scaled.height() - box.height()) / 2, box.width(), box.height()));
}

void paintBanner(QPainter* p, const QRect& box, const QPixmap& picture, const QColor& band) {
    if (picture.isNull()) p->fillRect(box, band.darker(115));
    else paintCovered(p, box, picture);
}

}
