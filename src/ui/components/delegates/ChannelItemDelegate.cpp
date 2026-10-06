#include "ChannelItemDelegate.h"
#include "src/ui/components/models/ChannelTreeRoles.h"

#include <QHash>
#include <QPainter>
#include <QSvgRenderer>
#include <QTreeView>

namespace {
    constexpr int kGlyph = 14;        ///< A category's chevron.
    constexpr int kChannelGlyph = 16; ///< A channel's kind.
    constexpr int kThreadGlyph = 14;  ///< A thread, a size down from its channel.
    constexpr int kThreadIndent = 20; ///< A thread's row, in from its channel's.

    /**
     * @brief An SVG in one colour, cached.
     * @param path The SVG.
     * @param size Edge in logical pixels.
     * @param colour Its colour.
     * @param ratio Device pixel ratio to draw at.
     * @return The glyph.
     */
    QPixmap svgGlyph(const QString& path, int size, const QColor& colour, qreal ratio) {
        static QHash<QString, QPixmap> cache;
        const QString key = path + QLatin1Char('|') + QString::number(size) + QLatin1Char('|')
                          + colour.name(QColor::HexArgb) + QLatin1Char('|') + QString::number(ratio);
        if (const auto it = cache.constFind(key); it != cache.constEnd()) return *it;

        QPixmap pm(QSize(size, size) * ratio);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(ratio);
        QSvgRenderer renderer(path);
        if (renderer.isValid()) {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            // The icons keep a margin inside their 24-unit grid that the drawn '#'
            // has none of; past it they stand as large as the '#' beside them.
            const qreal over = size * 0.08;
            renderer.render(&p, QRectF(-over, -over, size + 2 * over, size + 2 * over));
            // The files ship their own grey; painted over so the glyph follows the theme.
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(QRectF(0, 0, size, size), colour);
        }
        cache.insert(key, pm);
        return pm;
    }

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
        // Pointing down when open, right when shut, the way file trees do.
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

QPixmap ChannelItemDelegate::typeGlyph(synapsys::model::ChannelType type, int size, const QColor& colour, qreal ratio) {
    using synapsys::model::ChannelType;
    if (type == ChannelType::Text) return hashGlyph(size, colour, ratio);

    return svgGlyph(QStringLiteral(":/icons/assets/channel-types/") + synapsys::model::channelTypeKey(type) + QStringLiteral(".svg"),
                    size, colour, ratio);
}

QPixmap ChannelItemDelegate::threadGlyph(int size, const QColor& colour, qreal ratio) {
    return svgGlyph(QStringLiteral(":/icons/assets/thread.svg"), size, colour, ratio);
}

void ChannelItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (!isThreadRow(index)) { QStyledItemDelegate::paint(painter, option, index); return; }
    QStyleOptionViewItem indented = option;
    indented.rect.setLeft(option.rect.left() + kThreadIndent);
    QStyledItemDelegate::paint(painter, indented, index);
}

void ChannelItemDelegate::initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const {
    QStyledItemDelegate::initStyleOption(option, index);
    const qreal ratio = view_ ? view_->devicePixelRatioF() : 1.0;
    const bool category = !index.parent().isValid();
    const bool thread = isThreadRow(index);
    const auto type = static_cast<synapsys::model::ChannelType>(index.data(ChannelTypeRole).toInt());
    const QPixmap glyph = category ? chevron(view_ && view_->isExpanded(index), glyphColour(*option), ratio)
                        : thread   ? threadGlyph(kThreadGlyph, glyphColour(*option), ratio)
                                   : typeGlyph(type, kChannelGlyph, glyphColour(*option), ratio);
    option->icon = QIcon(glyph);
    const int edge = category ? kGlyph : thread ? kThreadGlyph : kChannelGlyph;
    option->decorationSize = QSize(edge, edge);
    option->features |= QStyleOptionViewItem::HasDecoration;
}
