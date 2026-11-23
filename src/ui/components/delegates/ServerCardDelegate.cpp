#include "ServerCardDelegate.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/ChosenRow.h"
#include "src/ui/components/models/ServerListModel.h"
#include "src/media/AvatarCache.h"
#include <QPainter>
#include <QPainterPath>
#include <QCryptographicHash>

using synapsys::ui::ServerListModel;

namespace {
    // Deterministic per server id, with saturation and lightness clamped so a
    // generated avatar never comes out neon or muddy.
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
    // With reduce motion on, only the row under the pointer moves.
    const synapsys::theme::DisplayPrefs::Play play(option.state & QStyle::State_MouseOver);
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

    // The chosen server as every list shows its chosen row: a quiet fill, the accent down its edge.
    if (option.state & QStyle::State_Selected) {
        synapsys::ui::paintChosenRow(painter, QRectF(r.adjusted(4, 2, -4, -2)));
    } else if (option.state & QStyle::State_MouseOver) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(255, 255, 255, 20));
        painter->drawRoundedRect(r.adjusted(4, 2, -4, -2), 6, 6);
    }

    // Clear of the chosen row's accent: the row's inset (4) and the accent (3), then the padding.
    constexpr int accentInset = 4 + static_cast<int>(synapsys::ui::kChosenBar);
    int iconX = r.left() + accentInset + padding;
    int iconY = r.top() + (r.height() - iconSize) / 2;
    QRect iconRect(iconX, iconY, iconSize, iconSize);

    QPixmap pix = icon.isEmpty()
        ? QPixmap()
        : AvatarCache::instance().get(serverId, icon, iconSize);

    if (!pix.isNull()) {
        painter->drawPixmap(iconRect, pix);
    } else {
        // Generated fallback: colored circle + initial letter.
        painter->setPen(Qt::NoPen);
        painter->setBrush(avatarColorForId(serverId));
        painter->drawEllipse(iconRect);

        QString initial = initialForName(name);

        QFont initialFont = option.font;
        initialFont.setBold(true);
        initialFont.setPixelSize(static_cast<int>(iconSize * 0.5));

        // The glyph outline is centred as a path rather than by font metrics, which
        // vary across platforms and kept landing off-centre.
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

    // Brighter on the chosen row, as the channel list's name is.
    const QColor bright = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-bright"));
    painter->setPen((option.state & QStyle::State_Selected) && bright.isValid() ? bright : option.palette.text().color());

    QFont font = option.font;
    font.setBold(true);
    painter->setFont(font);
    painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, name);

    painter->restore();
}

QSize ServerCardDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    Q_UNUSED(index);
    return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(56));
}
