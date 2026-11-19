/**
 * @file ChannelItemDelegate.h
 * @brief Gives the channel list its glyphs: each channel's kind, a chevron on categories.
 * @author SashexSRB
 *
 * The glyph goes in as the row's icon rather than being painted over it, so
 * the theme still draws the row, its hover and its selection, and the text
 * keeps the theme's colours.
 */

#pragma once

#include "src/model/ChannelType.h"

#include <QHash>
#include <QPixmap>
#include <QStyledItemDelegate>
#include <QVector>

#include <functional>

class QTreeView;
struct VoiceFace;

/**
 * @class ChannelItemDelegate
 * @brief Adds each channel's kind, '#' for text, and an open or shut chevron to categories.
 *
 * A thread's row, under its channel, carries no glyph: a line runs down from
 * its channel's glyph and turns into its name.
 */
class ChannelItemDelegate : public QStyledItemDelegate {
public:
    /**
     * @brief Constructs the delegate.
     * @param view The channel tree, asked whether each category is open.
     */
    explicit ChannelItemDelegate(QTreeView* view);

    /**
     * @brief The '#' that marks a text channel, an icon rather than typed so it
     *        has the same weight at any size and in any font.
     * @param size Edge in logical pixels.
     * @param colour Its colour.
     * @param ratio Device pixel ratio to draw at.
     * @return The glyph.
     */
    static QPixmap hashGlyph(int size, const QColor& colour, qreal ratio);

    /**
     * @brief The glyph of a kind of channel: the '#' for text, an icon for the rest.
     * @param type The kind.
     * @param size Edge in logical pixels.
     * @param colour Its colour.
     * @param ratio Device pixel ratio to draw at.
     * @return The glyph.
     */
    static QPixmap typeGlyph(synapsys::model::ChannelType type, int size, const QColor& colour, qreal ratio);

    /**
     * @brief The glyph of a thread.
     * @param size Edge in logical pixels.
     * @param colour Its colour.
     * @param ratio Device pixel ratio to draw at.
     * @return The glyph.
     */
    static QPixmap threadGlyph(int size, const QColor& colour, qreal ratio);

    /** @brief How far a channel's row (its fill, its hover, the chosen mark) stays in from the list's sides (17h-fix). */
    static constexpr int kRowInset = 4;

    /** @brief A channel's row, at 100 % text. */
    static constexpr int kChannelRowHeight = 32;

    /** @brief A category's row, at 100 % text, its name centred in it. */
    static constexpr int kCategoryRowHeight = 24;

    /** @return Where a category's badge (CategoryBadgeRole) stands in its row; empty for none. */
    static QRect categoryBadgeBox(const QRect& row, const QModelIndex& category);

    /** @brief A channel's glyph, at 100 % text. */
    static constexpr int kChannelGlyphSize = 16;

    /**
     * @brief Draws a thread's row as a line from its channel turning into its name, and a channel with
     *        threads with the start of that line; anything else as the theme does.
     */
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /** @brief Who is in a voice or streaming channel's call, by its row, each with their 20 px face drawn; empty for nobody. */
    using CallFaces = std::function<QVector<VoiceFace>(const QModelIndex& channel)>;

    /**
     * @brief Where the faces under a voice or streaming channel come from (board Sidebar: a stack and
     *        "9 in voice"; under a streaming one those live and "3 live · 9 here", with LIVE on its row).
     *
     * A channel with people in its call is that much taller; the view is told
     * to lay out again when the calls change.
     */
    void setCallFaces(CallFaces faces) { callFaces_ = std::move(faces); }

    /** @brief How many are in a voice channel's call, by its row: all a row's height needs, so no face is drawn for it. */
    using CallCount = std::function<int(const QModelIndex& channel)>;
    void setCallCount(CallCount count) { callCount_ = std::move(count); }

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override;

private:
    /**
     * @brief A category's header as every channel list draws it: the
     *        name, small and muted, from @p inset, then the chevron 4 px after it, down while open, right while folded.
     * @param painter The row's painter.
     * @param row The header's box; the name is centred in its height.
     * @param inset From the box's left edge to the name.
     * @param name The words, elided to fit.
     * @param open Whether the category is open.
     * @param ink The words' and the chevron's colour.
     * @param base The font the header's is made from.
     * @param reserved Kept clear at the box's right end (a "+", a badge).
     */
    static void paintCategoryHeader(QPainter* painter, const QRect& row, int inset, const QString& name, bool open,
                                    const QColor& ink, const QFont& base, int reserved);

    /** @return Where a channel row's glyph stands in the row's box (its fill's): 8 px in, centered. */
    static QRect channelGlyphBox(const QRect& box);

    /**
     * @brief A channel's row as every channel list draws it, over its
     *        fill: the glyph 8 px into the row's box, the name 8 px after it, elided 8 px (plus @p reserved) before the
     *        box's right end.
     * @param painter The row's painter.
     * @param box The row's box, as its fill or its chosen mark covers it.
     * @param glyph The channel's kind, kChannelGlyph px.
     * @param name Its name.
     * @param font The name's font.
     * @param ink The name's color.
     * @param reserved Kept clear before the right end (counts, LIVE).
     */
    static void paintChannelRow(QPainter* painter, const QRect& box, const QPixmap& glyph, const QString& name, const QFont& font,
                                const QColor& ink, int reserved);

    /** @brief Where a channel's line to its threads runs, and how far its name sits from its glyph. */
    struct Spine {
        qreal x = 0;  ///< Under the middle of its glyph.
        int gap = 6;  ///< From its glyph's right edge to its name.
    };

    /** @return A channel's spine, laid out in @p option. */
    Spine measure(const QStyleOptionViewItem& option, const QModelIndex& channel) const;

    /** @return A channel's spine as its row was last drawn, or worked out from a thread's option. */
    Spine spineOf(const QModelIndex& channel, const QStyleOptionViewItem& threadOption) const;

    /**
     * @brief A category's row is shorter than a channel's, its name centred in it; a voice
     *        channel with people in its call is taller, by the row of their faces.
     */
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /**
     * @brief A category's row: its name small and muted, the chevron after it.
     *
     * Brighter under the pointer; lit as a channel is where the tree marks the current row.
     */
    void paintCategory(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;


    /** @brief A thread's name, @p gap after the end of its line, in a pill when pointed at or chosen. */
    void paintThreadPill(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                         qreal lineEnd, int gap) const;

    QTreeView* view_;

    /** @brief Each channel's spine as last drawn, by its id, for its threads' line to meet it. */
    mutable QHash<QString, Spine> spines_;

    /** @brief See setCallFaces(). */
    CallFaces callFaces_;
    CallCount callCount_;

    /** @return Whether @p index is a voice or streaming channel's row. */
    static bool isCallRow(const QModelIndex& index);

    /** @return The faces under @p index's row; none for anything but a voice or streaming channel. */
    QVector<VoiceFace> facesOf(const QModelIndex& index) const;

    /** @brief The faces and "N in voice" under a voice channel, or those live and "3 live · 9 here" under a streaming one. */
    void paintFaces(QPainter* painter, const QRect& rect, const QVector<VoiceFace>& faces, bool streaming) const;

    /** @return Whether @p index is a streaming channel with someone live: LIVE at its row's right end. */
    bool showsLive(const QModelIndex& index) const;
};
