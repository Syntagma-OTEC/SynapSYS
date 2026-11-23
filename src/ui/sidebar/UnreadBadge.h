/**
 * @file UnreadBadge.h
 * @brief The red count pill on channel and conversation rows, and the roles it reads.
 * @author SashexSRB
 */

#pragma once

#include "src/theme/Typography.h"

#include <QFont>
#include <QPainter>
#include <QRect>

namespace UnreadBadge {

    /** @brief Channel rows: whether anything arrived since it was last read. */
    constexpr int ChannelUnreadRole = Qt::UserRole + 20;

    /** @brief Channel rows: how many of those messages mention the logged-in account. */
    constexpr int ChannelMentionCountRole = Qt::UserRole + 21;

    /**
     * @brief Paints a count pill at the right-hand end of a row.
     * @param painter The painter.
     * @param row The row's rectangle.
     * @param count The number to show; past 99 it reads "99+".
     * @param baseFont The row's font, which the pill's is derived from.
     */
    /**
     * @brief How much of a row's right end the pill takes, gap included.
     * @return 0 when there is no pill.
     */
    inline int width(const QRect& row, int count, const QFont& baseFont) {
        if (count <= 0) return 0;
        QFont f = baseFont;
        f.setBold(true);
        f = synapsys::theme::textFont(synapsys::theme::Text::Badge, f);
        const int h = std::min(row.height() - 4, 16);
        return std::max(h, QFontMetrics(f).horizontalAdvance(count > 99 ? QStringLiteral("99+") : QString::number(count)) + 10) + 8;
    }

    inline void paint(QPainter* painter, const QRect& row, int count, const QFont& baseFont) {
        if (count <= 0) return;

        const QString label = count > 99 ? QStringLiteral("99+") : QString::number(count);

        QFont f = baseFont;
        f.setBold(true);
        f = synapsys::theme::textFont(synapsys::theme::Text::Badge, f);
        const QFontMetrics fm(f);

        const int h = std::min(row.height() - 4, 16);
        const int w = std::max(h, fm.horizontalAdvance(label) + 10);
        const QRect pill(row.right() - w - 8, row.center().y() - h / 2 + 1, w, h);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(242, 63, 67));
        painter->drawRoundedRect(pill, h / 2.0, h / 2.0);
        painter->setPen(Qt::white);
        painter->setFont(f);
        painter->drawText(pill, Qt::AlignCenter, label);
        painter->restore();
    }

}
