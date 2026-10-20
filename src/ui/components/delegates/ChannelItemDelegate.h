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

class QTreeView;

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

    /**
     * @brief Draws a thread's row as a line from its channel turning into its name, and a channel with
     *        threads with the start of that line; anything else as the theme does.
     */
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override;

private:
    /** @brief Where a channel's line to its threads runs, and how far its name sits from its glyph. */
    struct Spine {
        qreal x = 0;  ///< Under the middle of its glyph.
        int gap = 6;  ///< From its glyph's right edge to its name.
    };

    /** @return A channel's spine, laid out in @p option. */
    Spine measure(const QStyleOptionViewItem& option, const QModelIndex& channel) const;

    /** @return A channel's spine as its row was last drawn, or worked out from a thread's option. */
    Spine spineOf(const QModelIndex& channel, const QStyleOptionViewItem& threadOption) const;

    /** @brief A category's row is shorter than a channel's, its name centred in it. */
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
};
