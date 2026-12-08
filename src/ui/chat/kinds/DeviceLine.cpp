#include "src/ui/chat/kinds/DeviceLine.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Icons.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QPainter>

int DeviceLine::height(const UiMessageDelegate&, const QStyleOptionViewItem& option, const QModelIndex&) const {
    constexpr int kPad = 10;   // above and below the words
    return QFontMetrics(synapsys::theme::textFont(synapsys::theme::Text::Meta, option.font)).height() + 2 * kPad;
}

void DeviceLine::paint(const UiMessageDelegate&, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const bool removed = index.data(UiMessageModel::DeviceChangeRole).toString() == QLatin1String("removed");
    const auto& theme = synapsys::theme::ThemeColors::instance();
    const QColor tone = theme.color(QStringLiteral("text-muted"));
    const QFont font = synapsys::theme::textFont(synapsys::theme::Text::Meta, option.font);
    const QFontMetrics fm(font);
    constexpr int kIcon = 14, kGap = 8, kSide = 12;

    // One call: a name holding "%2" stays a name.
    const QString who = index.data(UiMessageModel::ContentRole).toString();
    const QString when = index.data(UiMessageModel::TimestampRole).toString();
    const QString line = removed ? UiMessageDelegate::tr("label.deviceLineRemoved").arg(who, when)
                                 : UiMessageDelegate::tr("label.deviceLineAdded").arg(who, when);

    // Centred as one piece, the words cut short when the column is narrow.
    const int room = std::max(0, option.rect.width() - 2 * kSide - kIcon - kGap);
    const QString shown = fm.elidedText(line, Qt::ElideRight, room);
    const int width = kIcon + kGap + fm.horizontalAdvance(shown);
    const int left = option.rect.left() + std::max(kSide, (option.rect.width() - width) / 2);

    const int iconTop = option.rect.top() + (option.rect.height() - kIcon) / 2;
    painter->drawPixmap(QPoint(left, iconTop), synapsys::ui::iconPixmap(removed ? u"device-removed" : u"device", kIcon, tone,
                                                                      painter->device()->devicePixelRatioF()));
    painter->setFont(font);
    painter->setPen(tone);
    painter->drawText(QRect(left + kIcon + kGap, option.rect.top(), fm.horizontalAdvance(shown) + 2, option.rect.height()),
                      Qt::AlignVCenter, shown);
}
