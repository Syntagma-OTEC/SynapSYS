#include "src/ui/chat/kinds/HubQuietRow.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Icons.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QPainter>

namespace {
    // 4 px 12 px 4 px 64 px out, under the text column like the board.
    QRect boxOf(const QRect& row) { return row.adjusted(64, 4, -12, -4); }
}

bool HubQuietRow::is(const QModelIndex& index) {
    return index.data(UiMessageModel::MessageIdRole).toString().startsWith(QLatin1String("divider-hubquiet-"));
}

int HubQuietRow::height(const UiMessageDelegate&, const QStyleOptionViewItem& option, const QModelIndex&) const {
    // The board's box: 4 px over and under it, 6 px inside, one fine line, at least the shield's 14 px.
    const QFontMetrics fm(synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font));
    return 4 + 6 + std::max(fm.height(), 14) + 6 + 4;
}

QRect HubQuietRow::whyRect(const QRect& row, const QFont& font) {
    const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, font);
    const QFontMetrics fm(fine);
    const QRect box = boxOf(row);
    const int w = fm.horizontalAdvance(UiMessageDelegate::tr("action.quietWhy"));
    return QRect(box.right() - 10 - w - 2, box.top(), w + 4, box.height());
}

void HubQuietRow::paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QRect box = boxOf(option.rect);
    const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
    const QFontMetrics fm(fine);
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;

    // A dashed frame, 6 px corners, nothing filled: a post not shown is quiet.
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPen dash(colors.color(QStringLiteral("border-hover")), 1, Qt::DashLine);
    painter->setPen(dash);
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);

    // The shield, the words, and Why? at the right end.
    const QColor muted = colors.color(QStringLiteral("text-muted"));
    int x = box.left() + 10;
    painter->drawPixmap(QPoint(x, box.center().y() - 7), synapsys::ui::iconPixmap(u"shield-alert", 14, muted, ratio));
    x += 14 + 8;
    const QRect why = whyRect(option.rect, option.font);
    painter->setFont(fine);
    painter->setPen(muted);
    const QString words = fm.elidedText(index.data(UiMessageModel::ContentRole).toString(), Qt::ElideRight, std::max(0, why.left() - 8 - x));
    painter->drawText(QRect(x, box.top(), fm.horizontalAdvance(words) + 1, box.height()), Qt::AlignLeft | Qt::AlignVCenter, words);
    painter->setPen(why.contains(d.hoveredPos_) ? colors.color(QStringLiteral("text-bright")) : colors.color(QStringLiteral("link")));
    painter->drawText(why, Qt::AlignCenter, UiMessageDelegate::tr("action.quietWhy"));
}

bool HubQuietRow::click(UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index, const QPoint& pos) const {
    if (!whyRect(option.rect, option.font).contains(pos)) return false;
    emit d.quietWhyRequested(index.data(UiMessageModel::MessageIdRole).toString());
    return true;
}
