/**
 * @file PlexusBadge.cpp
 * @brief Implementation of PlexusBadge.h.
 * @author SashexSRB
 */

#include "PlexusBadge.h"

#include "src/network/wire/HubWire.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Avatars.h"
#include "src/media/AvatarCache.h"
#include "src/store/AvatarStore.h"

#include <QFont>
#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QSet>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPaintDevice>

#include <algorithm>
#include <cmath>

namespace synapsys::ui::plexus {

QColor badgeColor(const QString& serverName) {
    // Its own seed, so a server and a person of the same name are not drawn alike.
    return avatar::colorFor(QStringLiteral("server:") + serverName.toLower());
}

QString badgeLetter(const QString& serverName) {
    const QString name = serverName.trimmed();
    return name.isEmpty() ? QStringLiteral("?") : name.left(1).toUpper();
}

namespace {
    std::function<QString(const QString&)>& iconSource() {
        static std::function<QString(const QString&)> source;
        return source;
    }

    /**
     * @return A server's icon, @p side device pixels across; null while it is not held or does not decode.
     *
     * Decoded once per icon and size, on the first paint that needs it (icons are few, and come through
     * AvatarCache::decodeUntrusted() like any picture another party chose); kept for the run, a few dozen at most.
     */
    QPixmap iconPixmap(const QString& hash, int side) {
        static QHash<QString, QPixmap> cache;
        static QSet<QString> failed;
        const QString key = hash + QLatin1Char('/') + QString::number(side);
        if (const auto it = cache.constFind(key); it != cache.constEnd()) return *it;
        if (failed.contains(key)) return {};

        const QString base64 = synapsys::utils::AvatarStore::instance().get(hash);
        if (base64.isEmpty()) return {};   // asked for; drawn once it is stored
        const QImage image = AvatarCache::decodeUntrusted(QByteArray::fromBase64(base64.toLatin1()));
        if (image.isNull()) {
            if (failed.size() < 256) failed.insert(key);
            return {};
        }

        if (cache.size() >= 64) cache.clear();
        const QPixmap pm = QPixmap::fromImage(image.scaled(side, side, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
        cache.insert(key, pm);
        return pm;
    }
}

void setIconSource(std::function<QString(const QString&)> iconHashOf) {
    iconSource() = std::move(iconHashOf);
}

void paintBadge(QPainter* painter, const QRectF& box, const QString& serverName, qreal radius, const QColor& ring, qreal ringWidth) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);

    // The border first, as wide as the board's, in the color of what it sits on; the badge inside it.
    QRectF inner = box;
    if (ring.isValid() && ringWidth > 0) {
        painter->setBrush(ring);
        painter->drawRoundedRect(box, radius, radius);
        inner = box.adjusted(ringWidth, ringWidth, -ringWidth, -ringWidth);
    }
    const qreal innerRadius = std::max<qreal>(1, radius - (ring.isValid() ? ringWidth / 2 : 0));

    // Its own icon where it has one (17g-3), in the badge's rounded square; else its letter on its color.
    const QString iconHash = iconSource() ? iconSource()(serverName) : QString();
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const int side = std::max(1, int(std::ceil(std::max(inner.width(), inner.height()) * ratio)));
    const QPixmap icon = iconHash.isEmpty() ? QPixmap() : iconPixmap(iconHash, side);
    if (!icon.isNull()) {
        QPainterPath clip;
        clip.addRoundedRect(inner, innerRadius, innerRadius);
        painter->setClipPath(clip, Qt::IntersectClip);
        const QRectF source((icon.width() - side) / 2.0, (icon.height() - side) / 2.0, side, side);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->drawPixmap(inner, icon, source);
        painter->restore();
        return;
    }

    painter->setBrush(badgeColor(serverName));
    painter->drawRoundedRect(inner, innerRadius, innerRadius);

    // The letter in the badge role, white, scaled to about half the badge's height (the boards' 7-10 px).
    const QFont letter = synapsys::theme::textFont(synapsys::theme::Text::Badge, painter->font());
    const QFontMetricsF fm(letter);
    const qreal scale = std::min<qreal>(1.0, inner.height() * 0.5 / std::max<qreal>(1.0, fm.capHeight()));
    painter->setFont(letter);
    painter->setPen(Qt::white);
    painter->translate(inner.center());
    painter->scale(scale, scale);
    const QRectF unscaled(-inner.width() / (2 * scale), -inner.height() / (2 * scale), inner.width() / scale, inner.height() / scale);
    painter->drawText(unscaled, Qt::AlignCenter, badgeLetter(serverName));
    painter->restore();
}

QColor hubBadgeColor(const QByteArray& serverKey) {
    // The boards' eight server colors; white letters read on each of them.
    static const QColor palette[8] = { QColor(0x2f, 0x6f, 0xd6), QColor(0xb5, 0x65, 0x2a), QColor(0x3b, 0x8a, 0x6e), QColor(0x7a, 0x6a, 0x9e),
                                       QColor(0x5f, 0x7f, 0x3a), QColor(0x8a, 0x5a, 0x2b), QColor(0x2e, 0x6b, 0x57), QColor(0x6b, 0x4f, 0xbb) };
    return palette[synapsys::controller::hubwire::badgePaletteIndex(serverKey)];
}

void paintHubBadge(QPainter* painter, const QRectF& box, const QString& shownName, const QByteArray& serverKey,
                   const QString& iconHash, qreal radius) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);

    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const int side = std::max(1, int(std::ceil(std::max(box.width(), box.height()) * ratio)));
    const QPixmap icon = iconHash.isEmpty() ? QPixmap() : iconPixmap(iconHash, side);
    if (!icon.isNull()) {
        QPainterPath clip;
        clip.addRoundedRect(box, radius, radius);
        painter->setClipPath(clip, Qt::IntersectClip);
        const QRectF source((icon.width() - side) / 2.0, (icon.height() - side) / 2.0, side, side);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->drawPixmap(box, icon, source);
        painter->restore();
        return;
    }

    painter->setBrush(hubBadgeColor(serverKey));
    painter->drawRoundedRect(box, radius, radius);
    const QFont letter = synapsys::theme::textFont(synapsys::theme::Text::Badge, painter->font());
    const QFontMetricsF fm(letter);
    const qreal scale = std::min<qreal>(1.0, box.height() * 0.5 / std::max<qreal>(1.0, fm.capHeight()));
    painter->setFont(letter);
    painter->setPen(Qt::white);
    painter->translate(box.center());
    painter->scale(scale, scale);
    const QRectF unscaled(-box.width() / (2 * scale), -box.height() / (2 * scale), box.width() / scale, box.height() / scale);
    painter->drawText(unscaled, Qt::AlignCenter, badgeLetter(shownName));
    painter->restore();
}

QString pictureKey(const QString& pictureHash) {
    return pictureHash.isEmpty() ? QString() : QStringLiteral("plexus:") + pictureHash;
}

void paintPersonWithBadge(QPainter* painter, const QRect& box, const QString& name, const QString& serverName, int badge,
                          const QColor& ringColor, const QString& pictureHash) {
    // Their picture once it is held and decoded (repainted on AvatarCache::avatarReady), their initial until then.
    // Kept under its hash: one picture is one entry, whoever shows it and whatever name it is shown with.
    const QString picture = pictureHash.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(pictureHash);
    painter->drawPixmap(box, avatar::of(name, picture, box.width(), false, picture.isEmpty() ? QString() : pictureKey(pictureHash)));
    if (serverName.isEmpty()) return;

    // Out past the picture's edge by a fifth of the badge, as the boards set it (-3 px of a 14-18 px badge).
    const int out = std::max(2, (badge + 2) / 5);
    const QRectF place(box.right() + 1 + out - badge, box.bottom() + 1 + out - badge, badge, badge);
    const qreal ringWidth = badge >= 22 ? 3 : 2;
    paintBadge(painter, place, serverName, badge >= 22 ? 6 : badge >= 18 ? 5 : 4, ringColor, ringWidth);
}

}
