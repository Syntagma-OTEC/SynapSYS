#include "ChannelItemDelegate.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/models/ChannelTreeRoles.h"

#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QTreeView>

#include <cmath>

namespace {
    constexpr int kGlyph = 14;        ///< A category's chevron.
    constexpr int kChannelGlyph = 16; ///< A channel's kind.
    constexpr qreal kElbowRadius = 6; ///< The turn from a channel's line into one of its threads.
    constexpr int kElbowReach = 5;    ///< How far past the turn the line runs before the thread's name.
    constexpr qreal kLineWidth = 1.6;

    /**
     * @return The line's colour: the text's, a little over a third of the way from the panel behind it.
     *         Opaque, so where the line meets itself or its neighbours nothing shows brighter.
     */
    QColor lineColour(const QStyleOptionViewItem& option) {
        const QColor ink = option.palette.text().color();
        QColor panel = synapsys::theme::ThemeColors::instance().color(QStringLiteral("bg-panel"));
        if (!panel.isValid()) panel = option.palette.base().color();

        constexpr float kInk = 0.37f;
        return QColor::fromRgbF(panel.redF() + (ink.redF() - panel.redF()) * kInk,
                                panel.greenF() + (ink.greenF() - panel.greenF()) * kInk,
                                panel.blueF() + (ink.blueF() - panel.blueF()) * kInk);
    }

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

ChannelItemDelegate::Spine ChannelItemDelegate::spineOf(const QModelIndex& channel, const QStyleOptionViewItem& threadOption) const {
    // Where the channel's own row put its glyph, as it was last drawn; a channel is drawn above its threads.
    const auto it = spines_.constFind(channel.data(PersistentIdRole).toString());
    if (it != spines_.constEnd()) return *it;

    // Not drawn yet: worked out from the thread's own option, which the view filled in the same way.
    QStyleOptionViewItem opt = threadOption;
    opt.rect = view_->visualRect(channel);
    return measure(opt, channel);
}

ChannelItemDelegate::Spine ChannelItemDelegate::measure(const QStyleOptionViewItem& option, const QModelIndex& channel) const {
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, channel);
    const QRect glyph = view_->style()->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, view_);
    const QRect text = view_->style()->subElementRect(QStyle::SE_ItemViewItemText, &opt, view_);

    // The gap as it is seen, from where the glyph's ink ends: hashGlyph() draws the '#' out to
    // 0.38 of its size right of its middle, and half its pen beyond.
    // The name starts where the style draws it: its box, in by the margin it keeps for focus.
    const qreal middle = glyph.left() + glyph.width() / 2.0;
    const qreal inked = middle + kChannelGlyph * 0.38 + std::max(1.4, kChannelGlyph / 9.0) / 2.0;
    const int margin = view_->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, view_) + 1;
    return Spine{ middle, std::max(4, int(std::lround(text.left() + margin - inked))) };
}

void ChannelItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (!view_ || !index.parent().isValid()) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    const QModelIndex threadOf = isThreadRow(index) ? index.parent() : index;
    const bool hasThreads = view_->isExpanded(threadOf) && index.model()->rowCount(threadOf) > 0;

    if (!isThreadRow(index)) {
        QStyledItemDelegate::paint(painter, option, index);
        if (!hasThreads) return;

        // A channel with threads: its line starts under its glyph and runs on into them,
        // from where its threads find it, with the gap between its glyph and its name.
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QRect glyph = view_->style()->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, view_);
        const Spine spine = measure(option, index);
        const qreal x = spine.x;
        spines_.insert(index.data(PersistentIdRole).toString(), spine);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(lineColour(option), kLineWidth, Qt::SolidLine, Qt::FlatCap));
        painter->drawLine(QPointF(x, glyph.bottom() + 4), QPointF(x, option.rect.bottom() + 1));
        painter->restore();
        return;
    }

    // A thread: the line down from its channel, turning into it; on to the next if there is one.
    const Spine spine = spineOf(threadOf, option);
    const qreal x = spine.x;
    const qreal mid = option.rect.top() + option.rect.height() / 2.0;
    const bool last = index.row() == index.model()->rowCount(threadOf) - 1;
    const qreal end = x + kElbowRadius + kElbowReach;

    // Flat ends that meet the rows above and below exactly, in one path.
    QPainterPath line;
    line.moveTo(x, option.rect.top());
    line.lineTo(x, mid - kElbowRadius);
    line.quadTo(x, mid, x + kElbowRadius, mid);
    line.lineTo(end, mid);
    if (!last) {
        line.moveTo(x, mid - kElbowRadius);
        line.lineTo(x, option.rect.bottom() + 1);
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(lineColour(option), kLineWidth, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(line);
    painter->restore();

    paintThreadPill(painter, option, index, end, spine.gap);
}

void ChannelItemDelegate::paintThreadPill(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                          qreal lineEnd, int gap) const {
    // Its name as far from the line as a channel's is from its glyph; drawn here, since the
    // theme pads every row alike. Lit when pointed at or chosen, in the theme's own colours.
    const auto& theme = synapsys::theme::ThemeColors::instance();
    const bool chosen = option.state & QStyle::State_Selected;
    const bool pointed = option.state & QStyle::State_MouseOver;
    const QRectF pill(lineEnd + 1, option.rect.top() + 1, option.rect.right() - 2 - (lineEnd + 1), option.rect.height() - 2);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    if (chosen || pointed) {
        const QColor fill = chosen ? theme.color(option.state & QStyle::State_Active ? QStringLiteral("accent")
                                                                                     : QStringLiteral("accent-pressed"))
                                   : theme.color(QStringLiteral("hover-surface"));
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill.isValid() ? fill : option.palette.highlight().color());
        painter->drawRoundedRect(pill, 6, 6);
    }

    const QColor chosenText = theme.color(QStringLiteral("selected-text"));
    painter->setPen(chosen ? (chosenText.isValid() ? chosenText : option.palette.highlightedText().color())
                           : option.palette.text().color());
    painter->setFont(option.font);
    const QRectF words(lineEnd + gap, pill.top(), pill.right() - 8 - (lineEnd + gap), pill.height());
    painter->drawText(words, Qt::AlignLeft | Qt::AlignVCenter,
                      option.fontMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, int(words.width())));
    painter->restore();
}

void ChannelItemDelegate::initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const {
    QStyledItemDelegate::initStyleOption(option, index);
    const qreal ratio = view_ ? view_->devicePixelRatioF() : 1.0;
    const bool category = !index.parent().isValid();
    const bool thread = isThreadRow(index);
    const auto type = static_cast<synapsys::model::ChannelType>(index.data(ChannelTypeRole).toInt());

    // A thread has no glyph: the line to its channel says what it is.
    if (thread) return;

    const QPixmap glyph = category ? chevron(view_ && view_->isExpanded(index), glyphColour(*option), ratio)
                                   : typeGlyph(type, kChannelGlyph, glyphColour(*option), ratio);
    option->icon = QIcon(glyph);
    const int edge = category ? kGlyph : kChannelGlyph;
    option->decorationSize = QSize(edge, edge);
    option->features |= QStyleOptionViewItem::HasDecoration;
}
