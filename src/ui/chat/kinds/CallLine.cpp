#include "src/ui/chat/kinds/CallLine.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Icons.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QPainter>

void CallLine::paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QString outcome = index.data(UiMessageModel::CallOutcomeRole).toString();
    const auto& theme = synapsys::theme::ThemeColors::instance();
    const bool missed = outcome == QLatin1String("missed");
    const bool happened = outcome.startsWith(QLatin1String("ended:"));
    const QColor tone = missed ? theme.color(QStringLiteral("danger"))
                      : happened ? theme.color(QStringLiteral("status-online")) : theme.color(QStringLiteral("text-muted"));
    const QFont font = synapsys::theme::textFont(synapsys::theme::Text::Meta, option.font);
    const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
    const QFontMetrics fm(font);
    constexpr int kPadding = 8, kAvatar = 40, kPhone = 18;
    const int phoneX = d.compact_ ? option.rect.left() + UiMessageDelegate::kMessageInset + kPadding
                                  : option.rect.left() + UiMessageDelegate::kMessageInset + kPadding + (kAvatar - kPhone) / 2;
    const int top = option.rect.top() + (option.rect.height() - kPhone) / 2;
    painter->drawPixmap(QPoint(phoneX, top), synapsys::ui::iconPixmap(u"phone", kPhone, tone, painter->device()->devicePixelRatioF()));
    int x = d.compact_ ? phoneX + kPhone + 8 : d.textColumnX(option.rect);
    const QString label = fm.elidedText(index.data(UiMessageModel::ContentRole).toString(), Qt::ElideRight,
                                        std::max(0, option.rect.right() - x - 160));
    painter->setFont(font);
    painter->setPen(missed ? tone : theme.color(QStringLiteral("text-primary")));
    painter->drawText(QRect(x, option.rect.top(), fm.horizontalAdvance(label) + 2, option.rect.height()), Qt::AlignVCenter, label);
    x += fm.horizontalAdvance(label) + 8;
    const QString when = index.data(UiMessageModel::ShortTimeRole).toString();
    painter->setFont(fine);
    painter->setPen(theme.color(QStringLiteral("text-faint")));
    painter->drawText(QRect(x, option.rect.top(), QFontMetrics(fine).horizontalAdvance(when) + 2, option.rect.height()), Qt::AlignVCenter, when);
    x += QFontMetrics(fine).horizontalAdvance(when) + 10;
    if (missed) {
        painter->setFont(font);
        painter->setPen(theme.color(QStringLiteral("link")));
        painter->drawText(QRect(x, option.rect.top(), fm.horizontalAdvance(UiMessageDelegate::tr("action.callBack")) + 2, option.rect.height()),
                          Qt::AlignVCenter, UiMessageDelegate::tr("action.callBack"));
    }
}

bool CallLine::click(UiMessageDelegate& d, const QStyleOptionViewItem&, const QModelIndex& index, const QPoint&) const {
    // A missed call's line calls back.
    if (index.data(UiMessageModel::CallOutcomeRole).toString() != QLatin1String("missed")) return false;
    emit d.callBackRequested();
    return true;
}
