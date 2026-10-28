#include "ChannelItemDelegate.h"

#include "src/ui/ChosenRow.h"
#include "src/ui/Icons.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/Voice/VoiceRoomsPanel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"

#include <QCoreApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QTreeView>

#include <cmath>

namespace {
    constexpr int kGlyph = 14;        ///< A category's chevron.
    constexpr int kCategoryText = 13; ///< A category's name, in pixels at 100 % text.
    constexpr int kCategoryInset = 8; ///< From the row's left edge to a category's name.
    constexpr int kCategoryHeight = 24; ///< A category's row, at 100 % text, its name centred in it.
    constexpr int kChannelGlyph = 16; ///< A channel's kind.
    constexpr qreal kElbowRadius = 6; ///< The turn from a channel's line into one of its threads.
    constexpr int kElbowReach = 5;    ///< How far past the turn the line runs before the thread's name.
    constexpr qreal kThreadRowScale = 0.75; ///< A thread's row against its channel's.
    constexpr qreal kLineWidth = 1.6;
    constexpr int kFacesHeight = 28;   ///< The row of faces under a voice channel (board Sidebar).
    constexpr int kFacesInset = 32;    ///< From the row's left edge to the first face.
    constexpr int kFace = 20;
    constexpr int kFaceStep = 15;      ///< Each face over the one before by 5 px.
    constexpr int kMaxFaces = 5;

    /**
     * @return The line's colour: the text's, a little over a third of the way from the panel behind it.
     *         Opaque, so where the line meets itself or its neighbours nothing shows brighter.
     */
    QColor lineColour(const QStyleOptionViewItem& option) {
        const QColor ink = option.palette.text().color();
        QColor panel = synapsys::theme::ThemeColors::instance().surface(QStringLiteral("bg-panel"));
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

    /** @return Down when open, right when shut, the way file trees do. */
    QPixmap chevron(bool open, const QColor& colour, qreal ratio) {
        return synapsys::ui::iconPixmap(open ? u"chevron-down" : u"chevron-right", kGlyph, colour, ratio);
    }
}

ChannelItemDelegate::ChannelItemDelegate(QTreeView* view)
    : QStyledItemDelegate(view), view_(view) {}

QPixmap ChannelItemDelegate::hashGlyph(int size, const QColor& colour, qreal ratio) {
    return synapsys::ui::iconPixmap(u"channel-types/text", size, colour, ratio);
}

QPixmap ChannelItemDelegate::typeGlyph(synapsys::model::ChannelType type, int size, const QColor& colour, qreal ratio) {
    using synapsys::model::ChannelType;
    if (type == ChannelType::Text) return hashGlyph(size, colour, ratio);
    return svgGlyph(QStringLiteral(":/icons/assets/icons/channel-types/") + synapsys::model::channelTypeKey(type) + QStringLiteral(".svg"),
                    size, colour, ratio);
}

QPixmap ChannelItemDelegate::threadGlyph(int size, const QColor& colour, qreal ratio) {
    return svgGlyph(QStringLiteral(":/icons/assets/icons/thread.svg"), size, colour, ratio);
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

    // The gap as it is seen, from where the glyph's ink ends: the '#' (channel-types/text) runs out
    // to 0.38 of its size right of its middle, and half its pen beyond.
    // The name starts where the style draws it: its box, in by the margin it keeps for focus.
    const qreal middle = glyph.left() + glyph.width() / 2.0;
    const qreal inked = middle + kChannelGlyph * 0.38 + std::max(1.4, kChannelGlyph / 9.0) / 2.0;
    const int margin = view_->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, view_) + 1;
    return Spine{ middle, std::max(4, int(std::lround(text.left() + margin - inked))) };
}

void ChannelItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    if (!view_) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }
    if (!index.parent().isValid()) {
        paintCategory(painter, option, index);
        return;
    }

    const QModelIndex threadOf = isThreadRow(index) ? index.parent() : index;
    const bool hasThreads = view_->isExpanded(threadOf) && index.model()->rowCount(threadOf) > 0;

    if (!isThreadRow(index)) {
        // A voice channel with people in its call: its own row on top, their faces under it.
        const QVector<VoiceFace> faces = facesOf(index);
        QStyleOptionViewItem row = option;
        if (!faces.isEmpty()) {
            const int below = synapsys::theme::DisplayPrefs::textPx(kFacesHeight);
            row.rect.setHeight(option.rect.height() - below);
            paintFaces(painter, QRect(option.rect.left(), row.rect.bottom() + 1, option.rect.width(), below), faces);
        }

        // Chosen: the fill and the accent under it, inset as the stylesheet insets an item.
        if (row.state & QStyle::State_Selected) synapsys::ui::paintChosenRow(painter, QRectF(row.rect).adjusted(2, 1, -2, -1));
        QStyledItemDelegate::paint(painter, row, index);
        if (!hasThreads) return;

        // A channel with threads: its line starts under its glyph and runs on into them,
        // from where its threads find it, with the gap between its glyph and its name.
        QStyleOptionViewItem opt = row;
        initStyleOption(&opt, index);
        const QRect glyph = view_->style()->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, view_);
        const Spine spine = measure(row, index);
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

QSize ChannelItemDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    // A thread's row is three quarters of its channel's, so the two read apart at a glance.
    if (isThreadRow(index)) {
        QSize size = QStyledItemDelegate::sizeHint(option, index.parent());
        size.setHeight(qRound(size.height() * kThreadRowScale));
        return size;
    }
    if (index.parent().isValid()) {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        if (!facesOf(index).isEmpty()) size.rheight() += synapsys::theme::DisplayPrefs::textPx(kFacesHeight);
        return size;
    }
    return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kCategoryHeight));
}

void ChannelItemDelegate::paintCategory(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto& theme = synapsys::theme::ThemeColors::instance();
    const bool chosen = option.state & QStyle::State_Selected;
    const bool pointed = option.state & QStyle::State_MouseOver;
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    if (chosen) synapsys::ui::paintChosenRow(painter, QRectF(option.rect).adjusted(2, 1, -2, -1));

    // Smaller than a channel's name and quieter, brighter when pointed at.
    QFont font = option.font;
    font.setBold(false);
    font.setWeight(QFont::DemiBold);
    font.setPixelSize(synapsys::theme::DisplayPrefs::textPx(kCategoryText));
    const QColor ink = theme.color(chosen ? QStringLiteral("text-bright") : pointed ? QStringLiteral("text-primary")
                                                                                 : QStringLiteral("text-muted"));
    const QColor colour = ink.isValid() ? ink : option.palette.text().color();

    // The name, then the chevron right after it.
    const QFontMetrics metrics(font);
    const int room = option.rect.width() - kCategoryInset - kGlyph - 4 - 8;
    const QString name = metrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, std::max(0, room));

    const QRect words(option.rect.left() + kCategoryInset, option.rect.top(), metrics.horizontalAdvance(name), option.rect.height());
    painter->setFont(font);
    painter->setPen(colour);
    painter->drawText(words, Qt::AlignLeft | Qt::AlignVCenter, name);

    const bool open = view_->isExpanded(index);
    painter->drawPixmap(QPointF(words.right() + 4, option.rect.top() + (option.rect.height() - kGlyph) / 2.0),
                        chevron(open, colour, ratio));
    painter->restore();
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
    if (chosen) {
        synapsys::ui::paintChosenRow(painter, pill);
    } else if (pointed) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(theme.surface(QStringLiteral("hover-surface")));
        painter->drawRoundedRect(pill, 6, 6);
    }

    const QColor chosenText = theme.color(QStringLiteral("text-bright"));
    painter->setPen(chosen ? (chosenText.isValid() ? chosenText : option.palette.highlightedText().color())
                           : option.palette.text().color());
    painter->setFont(option.font);
    // Clear of the accent a chosen pill has, chosen or not, so the name never moves.
    const qreal start = std::max(lineEnd + gap, pill.left() + synapsys::ui::kChosenBar + 5);
    const QRectF words(start, pill.top(), pill.right() - 8 - start, pill.height());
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

    // A category draws its own chevron, after its name: see paintCategory().
    if (category) return;

    // Chosen, the glyph is as bright as the name.
    const QColor bright = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-bright"));
    const QColor glyph = option->state & QStyle::State_Selected && bright.isValid() ? bright : glyphColour(*option);
    option->icon = QIcon(typeGlyph(type, kChannelGlyph, glyph, ratio));
    option->decorationSize = QSize(kChannelGlyph, kChannelGlyph);
    option->features |= QStyleOptionViewItem::HasDecoration;
}

QVector<VoiceFace> ChannelItemDelegate::facesOf(const QModelIndex& index) const {
    if (!callFaces_ || !index.parent().isValid() || isThreadRow(index)) return {};
    if (static_cast<synapsys::model::ChannelType>(index.data(ChannelTypeRole).toInt()) != synapsys::model::ChannelType::Voice) return {};
    return callFaces_(index.data(PersistentIdRole).toString().toULongLong());
}

void ChannelItemDelegate::paintFaces(QPainter* painter, const QRect& rect, const QVector<VoiceFace>& faces) const {
    const auto& theme = synapsys::theme::ThemeColors::instance();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // Up to five faces, each over the one before, ringed in the panel's colour or in green while talking.
    const int shown = std::min<int>(kMaxFaces, int(faces.size()));
    const qreal top = rect.top() + (rect.height() - kFace) / 2.0;
    for (int i = shown - 1; i >= 0; --i) {
        const QRectF at(rect.left() + kFacesInset + i * kFaceStep, top, kFace, kFace);
        painter->drawPixmap(at.toRect(), faces[i].picture);
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(faces[i].speaking ? theme.color(QStringLiteral("status-online")) : theme.surface(QStringLiteral("bg-panel")), 2));
        painter->drawEllipse(at.adjusted(1, 1, -1, -1));
    }

    QFont font = painter->font();
    font.setPixelSize(synapsys::theme::DisplayPrefs::textPx(12));
    painter->setFont(font);
    painter->setPen(theme.color(QStringLiteral("text-muted")));
    const int x = rect.left() + kFacesInset + (shown - 1) * kFaceStep + kFace + 6;
    const QString words = QCoreApplication::translate("ChannelItemDelegate", "label.voiceInVoice").arg(faces.size());
    painter->drawText(QRect(x, rect.top(), std::max(0, rect.right() - 8 - x), rect.height()), Qt::AlignVCenter | Qt::AlignLeft,
                      QFontMetrics(font).elidedText(words, Qt::ElideRight, std::max(0, rect.right() - 8 - x)));
    painter->restore();
}
