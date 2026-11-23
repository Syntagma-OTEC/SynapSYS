#include "ServerCardDelegate.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/rows/ChosenRow.h"
#include "src/ui/base/rows/ServerIcon.h"
#include "ServerListModel.h"
#include <QPainter>

using synapsys::ui::ServerListModel;

void ServerCardDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    // With reduce motion on, only the row under the pointer moves.
    const synapsys::theme::DisplayPrefs::Play play(option.state & QStyle::State_MouseOver);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QString name     = index.data(ServerListModel::NameRole).toString();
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

    synapsys::ui::servericon::paint(painter, QRectF(iconRect), { name, {}, icon, {} }, iconSize / 2.0);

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
