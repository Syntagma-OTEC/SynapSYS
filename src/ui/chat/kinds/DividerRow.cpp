#include "src/ui/chat/kinds/DividerRow.h"

#include "src/theme/Typography.h"
#include "src/ui/chat/UiMessageModel.h"

#include <QPainter>

void DividerRow::paint(const UiMessageDelegate&, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QString label = index.data(UiMessageModel::ContentRole).toString();

    // A hub's "Waiting to send · n" reads as the day's line does; any other event in italics.
    const bool waitingLine = index.data(UiMessageModel::MessageIdRole).toString() == QLatin1String("divider-hubwaiting");
    QFont dividerFont = option.font;
    dividerFont.setItalic(!waitingLine);
    dividerFont = synapsys::theme::textFont(waitingLine ? synapsys::theme::Text::Label : synapsys::theme::Text::Meta, dividerFont);
    painter->setFont(dividerFont);

    const QFontMetrics fm(dividerFont);
    constexpr int kGap = 12, kMargin = 16;
    const QRect r = option.rect.adjusted(kMargin, 0, -kMargin, 0);
    const QString shown = fm.elidedText(label, Qt::ElideRight, std::max(0, r.width() - 2 * (kGap + 24)));
    const int textWidth = fm.horizontalAdvance(shown);
    const int y = r.center().y();
    const int textLeft = r.center().x() - textWidth / 2;

    QColor line(150, 150, 150, 70);
    painter->setPen(line);
    if (textLeft - kGap > r.left()) painter->drawLine(r.left(), y, textLeft - kGap, y);
    if (textLeft + textWidth + kGap < r.right()) painter->drawLine(textLeft + textWidth + kGap, y, r.right(), y);
    painter->setPen(QColor(150, 150, 150));
    painter->drawText(r, Qt::AlignCenter, shown);
}
