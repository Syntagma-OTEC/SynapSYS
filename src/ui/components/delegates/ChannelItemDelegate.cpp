#include "ChannelItemDelegate.h"

#include <QPainter>
#include <QTreeView>

namespace {
    constexpr int kGlyph = 14;

    QColor glyphColour(const QStyleOptionViewItem& option) {
        QColor c = option.palette.text().color();
        c.setAlpha(150);
        return c;
    }

    QPixmap chevron(bool open, const QColor& colour, qreal ratio) {
        QPixmap pm(QSize(kGlyph, kGlyph) * ratio);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(ratio);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(colour, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const qreal c = kGlyph / 2.0, r = kGlyph * 0.22;
        QPolygonF v;
        // Pointing down when open, right when shut, the way file trees and Discord do.
        if (open) v << QPointF(c - r * 1.4, c - r * 0.6) << QPointF(c, c + r * 0.8) << QPointF(c + r * 1.4, c - r * 0.6);
        else      v << QPointF(c - r * 0.6, c - r * 1.4) << QPointF(c + r * 0.8, c) << QPointF(c - r * 0.6, c + r * 1.4);
        p.drawPolyline(v);
        return pm;
    }
}

ChannelItemDelegate::ChannelItemDelegate(QTreeView* view)
    : QStyledItemDelegate(view), view_(view) {}

QPixmap ChannelItemDelegate::hashGlyph(int size, const QColor& colour, qreal ratio) {
    QPixmap pm(QSize(size, size) * ratio);
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(ratio);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(colour, std::max(1.4, size / 9.0), Qt::SolidLine, Qt::RoundCap));
    const qreal s = size;
    // Two leaning uprights and two bars.
    p.drawLine(QPointF(s * 0.42, s * 0.14), QPointF(s * 0.32, s * 0.86));
    p.drawLine(QPointF(s * 0.70, s * 0.14), QPointF(s * 0.60, s * 0.86));
    p.drawLine(QPointF(s * 0.16, s * 0.37), QPointF(s * 0.88, s * 0.37));
    p.drawLine(QPointF(s * 0.12, s * 0.63), QPointF(s * 0.84, s * 0.63));
    return pm;
}

void ChannelItemDelegate::initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const {
    QStyledItemDelegate::initStyleOption(option, index);
    const qreal ratio = view_ ? view_->devicePixelRatioF() : 1.0;
    const bool category = !index.parent().isValid();
    const QPixmap glyph = category ? chevron(view_ && view_->isExpanded(index), glyphColour(*option), ratio)
                                   : hashGlyph(kGlyph, glyphColour(*option), ratio);
    option->icon = QIcon(glyph);
    option->decorationSize = QSize(kGlyph, kGlyph);
    option->features |= QStyleOptionViewItem::HasDecoration;
}
