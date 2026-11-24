/**
 * @file RowWash.cpp
 * @brief Implementation of RowWash.h.
 * @author SashexSRB
 */

#include "RowWash.h"

#include "src/theme/ThemeColors.h"

#include <QPainter>
#include <QStyleOptionViewItem>

namespace synapsys::ui {

void paintRowWash(QPainter* p, const QStyleOptionViewItem& option, int inset) {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    if (option.state & QStyle::State_MouseOver) {
        p->setPen(Qt::NoPen);
        p->setBrush(colors.color(QStringLiteral("hover-surface")));
        p->drawRoundedRect(QRectF(option.rect).adjusted(0, 1, 0, -1), 8, 8);
    } else {
        p->setPen(colors.color(QStringLiteral("border-subtle")));
        p->drawLine(option.rect.left() + inset, option.rect.bottom(), option.rect.right() - inset, option.rect.bottom());
    }
}

}
