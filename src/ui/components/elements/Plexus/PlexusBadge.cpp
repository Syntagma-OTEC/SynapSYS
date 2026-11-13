/**
 * @file PlexusBadge.cpp
 * @brief Implementation of PlexusBadge.h.
 * @author SashexSRB
 */

#include "PlexusBadge.h"

#include "src/theme/Typography.h"
#include "src/ui/Avatars.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPaintDevice>

#include <algorithm>

namespace synapsys::ui::plexus {

QColor badgeColor(const QString& serverName) {
    // Its own seed, so a server and a person of the same name are not drawn alike.
    return avatar::colorFor(QStringLiteral("server:") + serverName.toLower());
}

QString badgeLetter(const QString& serverName) {
    const QString name = serverName.trimmed();
    return name.isEmpty() ? QStringLiteral("?") : name.left(1).toUpper();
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
    painter->setBrush(badgeColor(serverName));
    const qreal innerRadius = std::max<qreal>(1, radius - (ring.isValid() ? ringWidth / 2 : 0));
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

void paintPersonWithBadge(QPainter* painter, const QRect& box, const QString& name, const QString& serverName, int badge,
                          const QColor& ringColor) {
    painter->drawPixmap(box, avatar::of(name, QString(), box.width()));
    if (serverName.isEmpty()) return;

    // Out past the picture's edge by a fifth of the badge, as the boards set it (-3 px of a 14-18 px badge).
    const int out = std::max(2, (badge + 2) / 5);
    const QRectF place(box.right() + 1 + out - badge, box.bottom() + 1 + out - badge, badge, badge);
    const qreal ringWidth = badge >= 22 ? 3 : 2;
    paintBadge(painter, place, serverName, badge >= 22 ? 6 : badge >= 18 ? 5 : 4, ringColor, ringWidth);
}

}
