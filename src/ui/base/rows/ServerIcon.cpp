/**
 * @file ServerIcon.cpp
 * @brief Implementation of ServerIcon.h.
 * @author SashexSRB
 */

#include "ServerIcon.h"

#include "src/media/AvatarCache.h"
#include "src/network/wire/HubWire.h"
#include "src/store/AvatarStore.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Avatars.h"

#include <QCache>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QPaintDevice>
#include <QPainter>
#include <QPainterPath>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace synapsys::ui {

namespace {
    struct Sources {
        ServerFace own;
        std::function<QString(const QString&)> linked;
    };

    Sources& sources() {
        static Sources s;
        return s;
    }

    /** @return @p face, with this server's picture when it is this server and carries none. */
    ServerFace resolved(ServerFace face) {
        const ServerFace& own = sources().own;
        if (face.iconBase64.isEmpty() && face.iconHash.isEmpty() && !face.key.isEmpty() && face.key == own.key) face.iconBase64 = own.iconBase64;
        return face;
    }

    /** @return The picture as base64 and the key it is kept under; both empty for none. */
    std::pair<QString, QString> pictureOf(const ServerFace& face) {
        if (!face.iconBase64.isEmpty())
            return { face.iconBase64, QStringLiteral("server:%1:%2").arg(qHash(face.iconBase64), 0, 16).arg(face.iconBase64.size()) };
        if (!face.iconHash.isEmpty()) return { utils::AvatarStore::instance().get(face.iconHash), QStringLiteral("plexus:") + face.iconHash };
        return {};
    }

    /** @return The picture filling a square of @p side device pixels; null while it is not held or does not decode. */
    QPixmap squarePicture(const QString& base64, const QString& key, int side) {
        static QCache<QString, QPixmap> cache(64);
        static QSet<QString> failed;
        const QString sized = key + QLatin1Char('/') + QString::number(side);
        if (const QPixmap* known = cache.object(sized)) return *known;
        if (base64.isEmpty() || failed.contains(sized)) return {};

        // Bytes another party chose: through the one decoder for them.
        const QImage image = AvatarCache::decodeUntrusted(QByteArray::fromBase64(base64.toLatin1()));
        if (image.isNull()) {
            if (failed.size() < 256) failed.insert(sized);
            return {};
        }
        const QImage filled = image.scaled(side, side, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        const QPixmap pm = QPixmap::fromImage(filled.copy((filled.width() - side) / 2, (filled.height() - side) / 2, side, side));
        cache.insert(sized, new QPixmap(pm));
        return pm;
    }
}

namespace servericon {

void setOwn(const QString& name, const QString& iconBase64) {
    sources().own.name = name;
    sources().own.iconBase64 = iconBase64;
}

void setOwnKey(const QByteArray& key) {
    sources().own.key = key;
}

ServerFace own() {
    return sources().own;
}

void setLinkedSource(std::function<QString(const QString&)> iconHashOf) {
    sources().linked = std::move(iconHashOf);
}

ServerFace linked(const QString& alias) {
    return { alias, {}, {}, sources().linked ? sources().linked(alias) : QString() };
}

QColor hubColor(const QByteArray& serverKey) {
    // The boards' eight server colors; white letters read on each of them.
    static const QColor palette[8] = { QColor(0x2f, 0x6f, 0xd6), QColor(0xb5, 0x65, 0x2a), QColor(0x3b, 0x8a, 0x6e), QColor(0x7a, 0x6a, 0x9e),
                                       QColor(0x5f, 0x7f, 0x3a), QColor(0x8a, 0x5a, 0x2b), QColor(0x2e, 0x6b, 0x57), QColor(0x6b, 0x4f, 0xbb) };
    return palette[controller::hubwire::badgePaletteIndex(serverKey)];
}

void paint(QPainter* painter, const QRectF& box, const ServerFace& face, qreal radius, const QColor& ring, qreal ringWidth) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter->setPen(Qt::NoPen);

    // The border first, in the color of what it sits on; the picture inside it.
    QRectF inner = box;
    if (ring.isValid() && ringWidth > 0) {
        painter->setBrush(ring);
        painter->drawRoundedRect(box, radius, radius);
        inner = box.adjusted(ringWidth, ringWidth, -ringWidth, -ringWidth);
        radius = std::max<qreal>(1, radius - ringWidth / 2);
    }

    // Its picture: a round one through the avatar cache (animated ones play), a rounded square decoded here.
    const ServerFace shown = resolved(face);
    const auto [base64, key] = pictureOf(shown);
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    QPixmap picture;
    if (!base64.isEmpty())
        picture = radius * 2 >= inner.width() ? AvatarCache::instance().get(key, base64, qRound(inner.width()))
                                              : squarePicture(base64, key, std::max(1, int(std::ceil(inner.width() * ratio))));
    if (!picture.isNull()) {
        QPainterPath clip;
        clip.addRoundedRect(inner, radius, radius);
        painter->setClipPath(clip, Qt::IntersectClip);
        painter->drawPixmap(inner, picture, QRectF(picture.rect()));
        painter->restore();
        return;
    }

    // Else its letter in white on its color, about half the square's height in small squares.
    painter->setBrush(shown.key.isEmpty() ? avatar::colorFor(QStringLiteral("server:") + shown.name.toLower()) : hubColor(shown.key));
    painter->drawRoundedRect(inner, radius, radius);
    const QFont letter = theme::textFont(theme::Text::Badge, painter->font());
    const qreal cap = std::min(inner.height() * 0.5, 6 + inner.height() * 0.2);
    const qreal scale = cap / std::max<qreal>(1.0, QFontMetricsF(letter).capHeight());
    painter->setFont(letter);
    painter->setPen(Qt::white);
    painter->translate(inner.center());
    painter->scale(scale, scale);
    const QRectF unscaled(-inner.width() / (2 * scale), -inner.height() / (2 * scale), inner.width() / scale, inner.height() / scale);
    painter->drawText(unscaled, Qt::AlignCenter, avatar::initialOf(shown.name));
    painter->restore();
}

QPixmap pixmap(const ServerFace& face, int size, qreal radius, qreal ratio) {
    if (ratio <= 0) ratio = qApp ? qApp->devicePixelRatio() : 1.0;
    QPixmap out(QSize(size, size) * ratio);
    out.setDevicePixelRatio(ratio);
    out.fill(Qt::transparent);
    QPainter p(&out);
    paint(&p, QRectF(0, 0, size, size), face, radius);
    return out;
}

}

ServerIcon::ServerIcon(int side, qreal radius, QWidget* parent) : QWidget(parent), radius_(radius) {
    setFixedSize(side, side);
    setAttribute(Qt::WA_TranslucentBackground, true);
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { update(); });
}

void ServerIcon::setServer(const ServerFace& face) {
    face_ = face;
    update();
}

void ServerIcon::paintEvent(QPaintEvent*) {
    QPainter p(this);
    servericon::paint(&p, QRectF(rect()), face_, radius_);
}

}
