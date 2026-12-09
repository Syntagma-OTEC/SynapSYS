/**
 * @file ChosenRow.h
 * @brief How a list shows the row that is chosen: a quiet fill with the accent down one edge.
 * @author SashexSRB
 */
#pragma once

#include "src/theme/ThemeColors.h"

#include <QPainter>
#include <QPainterPath>
#include <QRectF>

namespace synapsys::ui {

    /** @brief Which edge of a chosen row the accent runs down. */
    enum class ChosenEdge { Left, Right };

    /** @brief How wide the accent is, and how round the row's corners are away from it and beside it. */
    inline constexpr qreal kChosenBar = 3;
    inline constexpr qreal kChosenRadius = 6;
    inline constexpr qreal kChosenBarRadius = 2;

    /** @brief Paints a row as chosen, under its words. */
    inline void paintChosenRow(QPainter* painter, const QRectF& row, ChosenEdge edge = ChosenEdge::Left) {
        const auto& theme = synapsys::theme::ThemeColors::instance();
        const bool left = edge == ChosenEdge::Left;

        // Tighter corners on the accent's side, as a border down one edge gives them.
        const qreal tight = kChosenBarRadius, wide = kChosenRadius;
        QPainterPath shape;
        shape.moveTo(row.left() + (left ? tight : wide), row.top());
        shape.lineTo(row.right() - (left ? wide : tight), row.top());
        shape.quadTo(row.right(), row.top(), row.right(), row.top() + (left ? wide : tight));
        shape.lineTo(row.right(), row.bottom() - (left ? wide : tight));
        shape.quadTo(row.right(), row.bottom(), row.right() - (left ? wide : tight), row.bottom());
        shape.lineTo(row.left() + (left ? tight : wide), row.bottom());
        shape.quadTo(row.left(), row.bottom(), row.left(), row.bottom() - (left ? tight : wide));
        shape.lineTo(row.left(), row.top() + (left ? tight : wide));
        shape.quadTo(row.left(), row.top(), row.left() + (left ? tight : wide), row.top());
        shape.closeSubpath();

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(theme.surface(QStringLiteral("border")));
        painter->drawPath(shape);

        painter->setClipPath(shape);
        const QRectF bar = left ? QRectF(row.left(), row.top(), kChosenBar, row.height())
                                : QRectF(row.right() - kChosenBar, row.top(), kChosenBar, row.height());
        painter->fillRect(bar, theme.color(QStringLiteral("accent")));
        painter->restore();
    }
}
