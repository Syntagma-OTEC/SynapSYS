#include "ChannelItemDelegate.h"
#include "src/ui/components/views/ChannelTreeView.h"
#include "src/theme/Typography.h"

#include "src/ui/ChosenRow.h"
#include "src/ui/Icons.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/Voice/VoiceRoomsPanel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"

#include <QCoreApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QTreeView>

#include <cmath>

namespace {
    /** @return The words of the LIVE mark on a streaming channel's row: small, bold, spaced. */
    QFont liveMarkFont() {
        QFont f;
        f = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, f);
        f.setWeight(QFont::Bold);
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        return f;
    }

    QSize liveMarkSize() {
        return { QFontMetrics(liveMarkFont()).horizontalAdvance(QCoreApplication::translate("ChannelItemDelegate", "label.streamLive")) + 12, 18 };
    }

    constexpr int kGlyph = 14;        ///< A category's chevron.
    constexpr int kCategoryText = 13; ///< A category's name, in pixels at 100 % text.
    constexpr int kCategoryInset = 8; ///< From the row's left edge to a category's name.
    constexpr int kChannelGlyph = ChannelItemDelegate::kChannelGlyphSize; ///< A channel's kind.
    constexpr qreal kElbowRadius = 6; ///< The turn from a channel's line into one of its threads.
    constexpr int kElbowReach = 5;    ///< How far past the turn the line runs before the thread's name.
    constexpr qreal kThreadRowScale = 0.75; ///< A thread's row against its channel's.
    constexpr qreal kLineWidth = 1.6;
    constexpr int kFacesHeight = 28;   ///< The row of faces under a voice channel (board Sidebar).
    constexpr int kFacesInset = 32;    ///< From the row's left edge to the first face.
    constexpr int kFace = 20;
    constexpr int kFaceStep = 15;      ///< Each face over the one before by 5 px.
    constexpr int kMaxFaces = 5;
    constexpr int kBadge = 16;         ///< A category's badge (a hub's host).
    constexpr int kNoteInset = 22;     ///< From the row's left edge to a category's note.

    /** @return A category's note's font (a hub's host offline). */
    QFont noteFont(const QFont& base) { return synapsys::theme::textFont(synapsys::theme::Text::FinePrint, base); }

    /** @return The height a category's note adds under its name: its line and 4 px. */
    int noteHeight(const QModelIndex& category, const QFont& base) {
        return category.data(CategoryNoteRole).toString().isEmpty() ? 0 : QFontMetrics(noteFont(base)).height() + 4;
    }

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

    /** @return A home channel row's box: its full width less the inset the stylesheet gives its hover. */
    QRect boxOf(const QRect& row) { return row.adjusted(ChannelItemDelegate::kRowInset, 0, -ChannelItemDelegate::kRowInset, 0); }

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
    Q_UNUSED(channel);
    const QRect glyph = channelGlyphBox(boxOf(option.rect));

    // The gap as it is seen, from where the glyph's ink ends: the '#' (channel-types/text) runs out
    // to 0.38 of its size right of its middle, and half its pen beyond.
    const qreal middle = glyph.left() + glyph.width() / 2.0;
    const qreal inked = middle + kChannelGlyph * 0.38 + std::max(1.4, kChannelGlyph / 9.0) / 2.0;
    return Spine{ middle, std::max(4, int(std::lround(glyph.right() + 1 + 8 - inked))) };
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
            paintFaces(painter, QRect(option.rect.left(), row.rect.bottom() + 1, option.rect.width(), below), faces,
                       static_cast<synapsys::model::ChannelType>(index.data(ChannelTypeRole).toInt()) == synapsys::model::ChannelType::Streaming);
        }

        // Chosen: the fill and the accent under it, inset as the stylesheet insets an item.
        if (row.state & QStyle::State_Selected) synapsys::ui::paintChosenRow(painter, QRectF(boxOf(row.rect)));
        // The theme draws the row's hover; the glyph and the name as every channel list draws them (paintChannelRow).
        QStyleOptionViewItem look = row;
        initStyleOption(&look, index);
        QStyleOptionViewItem plain = look;
        plain.text.clear();
        plain.icon = QIcon();
        plain.features &= ~QStyleOptionViewItem::HasDecoration;
        view_->style()->drawControl(QStyle::CE_ItemViewItem, &plain, painter, view_);
        const QRect glyphAt = channelGlyphBox(boxOf(row.rect));
        const bool selected = row.state & QStyle::State_Selected;
        const QColor bright = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-bright"));
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1;
        // LIVE stands 8 px from the row's full right end: the name keeps 6 px clear of it.
        paintChannelRow(painter, boxOf(row.rect), look.icon.pixmap(QSize(kChannelGlyph, kChannelGlyph), ratio), look.text, look.font,
                        selected && bright.isValid() ? bright
                        : look.palette.color(look.state & QStyle::State_Enabled ? QPalette::Normal : QPalette::Disabled, QPalette::Text),
                        showsLive(index) ? liveMarkSize().width() + 6 - kRowInset : 0);

        // Someone live in a streaming channel: the red LIVE at the row's end, its name cut short before it.
        if (showsLive(index)) {
            const QSize mark = liveMarkSize();
            const QRectF box(row.rect.right() - 8 - mark.width(), row.rect.top() + (row.rect.height() - mark.height()) / 2.0,
                             mark.width(), mark.height());
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);
            painter->setBrush(synapsys::theme::ThemeColors::instance().color(QStringLiteral("accent")));
            painter->drawRoundedRect(box, 4, 4);
            painter->setFont(liveMarkFont());
            painter->setPen(Qt::white);
            painter->drawText(box, Qt::AlignCenter, QCoreApplication::translate("ChannelItemDelegate", "label.streamLive"));
            painter->restore();
        }
        if (!hasThreads) return;

        // A channel with threads: its line starts under its glyph and runs on into them,
        // from where its threads find it, with the gap between its glyph and its name.
        const QRect glyph = glyphAt;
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
        size.setHeight(qRound(synapsys::theme::DisplayPrefs::textPx(kChannelRowHeight) * kThreadRowScale));
        return size;
    }
    if (index.parent().isValid()) {
        // As tall as a hub channel's row (17h-fix), whatever the stylesheet's padding would make it.
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(synapsys::theme::DisplayPrefs::textPx(kChannelRowHeight));

        // Only whether anyone is there matters to the height: not their faces, which cost a picture each.
        const bool anyone = isCallRow(index) && (callCount_ ? callCount_(index) > 0 : !facesOf(index).isEmpty());
        if (anyone) size.rheight() += synapsys::theme::DisplayPrefs::textPx(kFacesHeight);
        return size;
    }
    return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kCategoryRowHeight) + noteHeight(index, option.font));
}

void ChannelItemDelegate::paintCategory(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto& theme = synapsys::theme::ThemeColors::instance();
    const bool chosen = option.state & QStyle::State_Selected;
    const bool pointed = option.state & QStyle::State_MouseOver;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    if (chosen) synapsys::ui::paintChosenRow(painter, QRectF(option.rect).adjusted(kRowInset, 1, -kRowInset, -1));

    // Brighter when pointed at, lit when chosen.
    const QColor ink = theme.color(chosen ? QStringLiteral("text-bright") : pointed ? QStringLiteral("text-primary")
                                                                                 : QStringLiteral("text-muted"));
    const QColor colour = ink.isValid() ? ink : option.palette.text().color();

    // Clear of the "+" a category may offer at the end of its row.
    // The header over its note, if it has one (a hub's host offline).
    const int note = noteHeight(index, option.font);
    const QRect header = option.rect.adjusted(0, 0, 0, -note);

    // A badge at the right end (a hub's host), the name kept 6 px clear of it.
    const QRect badge = categoryBadgeBox(header, index);
    if (!badge.isEmpty())
        synapsys::ui::plexus::paintHubBadge(painter, QRectF(badge), index.data(CategoryBadgeRole).toString(),
                                            index.data(CategoryBadgeKeyRole).toByteArray(), index.data(CategoryBadgeIconRole).toString(), 4);

    const auto* tree = qobject_cast<const ChannelTreeView*>(view_);
    const int plus = tree && tree->offersCreate(index) ? ChannelTreeView::kCreateRoom : !badge.isEmpty() ? header.right() + 1 - badge.left() + 6 - 8 : 0;
    paintCategoryHeader(painter, header, kCategoryInset, index.data(Qt::DisplayRole).toString(), view_->isExpanded(index), colour,
                        option.font, plus);

    if (note > 0) {
        const QFont font = noteFont(option.font);
        painter->setFont(font);
        painter->setPen(theme.color(QStringLiteral("warning-text")));
        const QRect words(option.rect.left() + kNoteInset, header.bottom() + 1, std::max(0, option.rect.width() - kNoteInset - 8), note - 4);
        painter->drawText(words, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(font).elidedText(index.data(CategoryNoteRole).toString(), Qt::ElideRight, words.width()));
    }
    painter->restore();
}

QRect ChannelItemDelegate::categoryBadgeBox(const QRect& row, const QModelIndex& category) {
    if (category.data(CategoryBadgeRole).toString().isEmpty()) return {};
    const int header = synapsys::theme::DisplayPrefs::textPx(kCategoryRowHeight);
    return QRect(row.right() - kRowInset - 4 - kBadge + 1, row.top() + (header - kBadge) / 2, kBadge, kBadge);
}

void ChannelItemDelegate::paintCategoryHeader(QPainter* painter, const QRect& row, int inset, const QString& name, bool open,
                                              const QColor& ink, const QFont& base, int reserved) {
    // Smaller than a channel's name and quieter.
    QFont font = base;
    font.setBold(false);
    font.setWeight(QFont::DemiBold);
    font = synapsys::theme::textFont(synapsys::theme::Text::Label, font);
    const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1;

    // The name, then the chevron right after it.
    const QFontMetrics metrics(font);
    const int room = row.width() - inset - kGlyph - 4 - 8 - reserved;
    const QString shown = metrics.elidedText(name, Qt::ElideRight, std::max(0, room));

    const QRect words(row.left() + inset, row.top(), metrics.horizontalAdvance(shown), row.height());
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setFont(font);
    painter->setPen(ink);
    painter->drawText(words, Qt::AlignLeft | Qt::AlignVCenter, shown);
    painter->drawPixmap(QPointF(words.right() + 4, row.top() + (row.height() - kGlyph) / 2.0), chevron(open, ink, ratio));
    painter->restore();
}

QRect ChannelItemDelegate::channelGlyphBox(const QRect& box) {
    return QRect(box.left() + 8, box.top() + (box.height() - kChannelGlyph) / 2, kChannelGlyph, kChannelGlyph);
}

void ChannelItemDelegate::paintChannelRow(QPainter* painter, const QRect& box, const QPixmap& glyph, const QString& name, const QFont& font,
                                          const QColor& ink, int reserved) {
    const QRect at = channelGlyphBox(box);
    const int x = at.right() + 1 + 8;
    const int room = std::max(0, box.right() - 8 - reserved - x);
    painter->save();
    painter->drawPixmap(at, glyph);
    painter->setFont(font);
    painter->setPen(ink);
    painter->drawText(QRect(x, box.top(), room, box.height()), Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(font).elidedText(name, Qt::ElideRight, room));
    painter->restore();
}

void ChannelItemDelegate::paintThreadPill(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                                          qreal lineEnd, int gap) const {
    // Its name as far from the line as a channel's is from its glyph; drawn here, since the
    // theme pads every row alike. Lit when pointed at or chosen, in the theme's own colours.
    const auto& theme = synapsys::theme::ThemeColors::instance();
    const bool chosen = option.state & QStyle::State_Selected;
    const bool pointed = option.state & QStyle::State_MouseOver;
    const QRectF pill(lineEnd + 1, option.rect.top() + 1, option.rect.right() - kRowInset - (lineEnd + 1), option.rect.height() - 2);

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
    // The same picture chosen or not: left to itself, the style tints a chosen row's icon with its highlight.
    const QPixmap kind = typeGlyph(type, kChannelGlyph, glyph, ratio);
    QIcon icon;
    for (QIcon::Mode mode : { QIcon::Normal, QIcon::Selected, QIcon::Active }) icon.addPixmap(kind, mode);
    option->icon = icon;
    option->decorationSize = QSize(kChannelGlyph, kChannelGlyph);
    option->features |= QStyleOptionViewItem::HasDecoration;

    // Room for LIVE at the end: paint() cuts the name short before it.
}

bool ChannelItemDelegate::isCallRow(const QModelIndex& index) {
    if (!index.parent().isValid() || isThreadRow(index)) return false;
    const auto type = static_cast<synapsys::model::ChannelType>(index.data(ChannelTypeRole).toInt());
    return type == synapsys::model::ChannelType::Voice || type == synapsys::model::ChannelType::Streaming;
}

QVector<VoiceFace> ChannelItemDelegate::facesOf(const QModelIndex& index) const {
    return callFaces_ && isCallRow(index) ? callFaces_(index) : QVector<VoiceFace>();
}

bool ChannelItemDelegate::showsLive(const QModelIndex& index) const {
    if (static_cast<synapsys::model::ChannelType>(index.data(ChannelTypeRole).toInt()) != synapsys::model::ChannelType::Streaming) return false;
    for (const VoiceFace& f : facesOf(index))
        if (f.live) return true;
    return false;
}

void ChannelItemDelegate::paintFaces(QPainter* painter, const QRect& rect, const QVector<VoiceFace>& all, bool streaming) const {
    const auto& theme = synapsys::theme::ThemeColors::instance();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // A streaming channel shows who is live while anyone is; everyone in it otherwise.
    QVector<VoiceFace> faces;
    for (const VoiceFace& f : all)
        if (f.live) faces.append(f);
    const int live = int(faces.size());
    if (!streaming || faces.isEmpty()) faces = all;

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
    font = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, font);
    painter->setFont(font);
    painter->setPen(theme.color(QStringLiteral("text-muted")));
    const int x = rect.left() + kFacesInset + (shown - 1) * kFaceStep + kFace + 6;
    const QString words = !streaming ? QCoreApplication::translate("ChannelItemDelegate", "label.voiceInVoice").arg(all.size())
                        : live > 0 ? QCoreApplication::translate("ChannelItemDelegate", "label.streamLiveHere").arg(live).arg(all.size())
                                   : QCoreApplication::translate("ChannelItemDelegate", "label.streamHere").arg(all.size());
    painter->drawText(QRect(x, rect.top(), std::max(0, rect.right() - 8 - x), rect.height()), Qt::AlignVCenter | Qt::AlignLeft,
                      QFontMetrics(font).elidedText(words, Qt::ElideRight, std::max(0, rect.right() - 8 - x)));
    painter->restore();
}
