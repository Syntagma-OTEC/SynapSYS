#include "ServerCardDelegate.h"
#include "../../model/qt/ServerListModel.h"
#include <QPainter>
#include <QPainterPath>
#include <QCryptographicHash>

using synapsys::ui::ServerListModel;

namespace {
    // Deterministic, pleasant background color for a generated avatar.
    // Same server id always produces the same color. Hue spread across the
    // wheel, saturation/lightness clamped to a muted-but-not-dull range so
    // nothing renders neon or muddy.
    QColor avatarColorForId(const QString& serverId) {
        QByteArray hash = QCryptographicHash::hash(serverId.toUtf8(), QCryptographicHash::Sha256);
        quint32 seed = 0;
        memcpy(&seed, hash.constData(), sizeof(seed));

        int hue = seed % 360;
        return QColor::fromHsl(hue, 110, 90); // saturation ~43%, lightness ~35%, out of 255 scale
    }

    // First letter of the first word, uppercase. Falls back to "?" if empty.
    QString initialForName(const QString& name) {
        QString trimmed = name.trimmed();
        if (trimmed.isEmpty()) return "?";
        return trimmed.left(1).toUpper();
    }
}

void ServerCardDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QString name     = index.data(ServerListModel::NameRole).toString();
    const QString serverId = index.data(ServerListModel::IdRole).toString();
    const QString icon     = index.data(ServerListModel::IconRole).toString();

    constexpr int padding = 8;
    constexpr int iconSize = 40;
    constexpr int iconSpacing = 12;

    QRect r = option.rect;

    // Selection/hover
    if (option.state & QStyle::State_Selected) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(option.palette.highlight());
        painter->drawRoundedRect(r.adjusted(4, 2, -4, -2), 6, 6);
    } else if (option.state & QStyle::State_MouseOver) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(255, 255, 255, 20));
        painter->drawRoundedRect(r.adjusted(4, 2, -4, -2), 6, 6);
    }

    int iconX = r.left() + padding;
    int iconY = r.top() + (r.height() - iconSize) / 2;
    QRect iconRect(iconX, iconY, iconSize, iconSize);

    QPixmap pix;
    if (!icon.isEmpty())
        pix.loadFromData(QByteArray::fromBase64(icon.toUtf8()));

    if (!pix.isNull()) {
        pix = pix.scaled(iconSize, iconSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        QPainterPath path;
        path.addEllipse(iconRect);
        painter->setClipPath(path);
        painter->drawPixmap(iconRect, pix);
        painter->setClipping(false);
    } else {
        // Generated fallback: colored circle + initial letter.
        painter->setPen(Qt::NoPen);
        painter->setBrush(avatarColorForId(serverId));
        painter->drawEllipse(iconRect);

        QString initial = initialForName(name);

        QFont initialFont = option.font;
        initialFont.setBold(true);
        initialFont.setPixelSize(static_cast<int>(iconSize * 0.5));

        // Build the actual glyph outline as a path, then center IT exactly,
        // rather than trusting font-metrics offsets (which vary across
        // platforms/backends and kept landing off-center).
        QPainterPath path;
        path.addText(0, 0, initialFont, initial);
        QRectF bounds = path.boundingRect();

        qreal dx = iconRect.center().x() - bounds.center().x();
        qreal dy = iconRect.center().y() - bounds.center().y();
        path.translate(dx, dy);

        painter->setPen(Qt::NoPen);
        painter->setBrush(Qt::white);
        painter->drawPath(path);
    }

    int textX = iconX + iconSize + iconSpacing;
    QRect textRect(textX, r.top(), r.width() - textX - padding, r.height());

    painter->setPen(option.state & QStyle::State_Selected
        ? option.palette.highlightedText().color()
        : option.palette.text().color()
    );
    QFont font = option.font;
    font.setBold(true);
    painter->setFont(font);
    painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, name);

    painter->restore();
}

QSize ServerCardDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    Q_UNUSED(index);
    return QSize(option.rect.width(), 56);
}
