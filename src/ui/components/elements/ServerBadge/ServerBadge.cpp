#include "ServerBadge.h"

#include "src/theme/ThemeColors.h"

#include <QFont>
#include <QImage>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace synapsys::ui {

QString serverInitials(const QString& name) {
    const QStringList words = name.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QString letters;
    if (words.size() >= 2) letters = QString(words[0].at(0)) + words[1].at(0);
    else if (!words.isEmpty()) letters = words[0].left(2);
    letters = letters.toUpper();
    return letters.isEmpty() ? QStringLiteral("?") : letters;
}

QPixmap serverBadge(const QString& name, const QString& iconBase64, int size, qreal ratio) {
    QPixmap out(QSize(size, size) * ratio);
    out.setDevicePixelRatio(ratio);
    out.fill(Qt::transparent);

    // As rounded as the board draws it: 9 at 32.
    const qreal radius = size * 9.0 / 32.0;
    QPainterPath shape;
    shape.addRoundedRect(QRectF(0, 0, size, size), radius, radius);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setClipPath(shape);

    // The server's own picture when it decodes; its initials on the accent otherwise.
    QImage picture;
    if (!iconBase64.isEmpty()) picture.loadFromData(QByteArray::fromBase64(iconBase64.toLatin1()));
    if (!picture.isNull()) {
        p.drawImage(QRectF(0, 0, size, size), picture);
        return out;
    }

    const auto& theme = synapsys::theme::ThemeColors::instance();
    p.fillPath(shape, theme.color(QStringLiteral("accent")));
    QFont font = p.font();
    font.setPixelSize(std::max(8, size * 13 / 32));
    font.setWeight(QFont::Bold);
    p.setFont(font);
    // White on the accent, as every accent button's words are.
    p.setPen(Qt::white);
    p.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, serverInitials(name));
    return out;
}

}
