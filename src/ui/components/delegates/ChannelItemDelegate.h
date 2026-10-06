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

#include <QPixmap>
#include <QStyledItemDelegate>

class QTreeView;

/**
 * @class ChannelItemDelegate
 * @brief Adds each channel's kind, '#' for text, and an open or shut chevron to categories.
 *
 * A thread's row, under its channel, is indented and carries the thread glyph.
 */
class ChannelItemDelegate : public QStyledItemDelegate {
public:
    /**
     * @brief Constructs the delegate.
     * @param view The channel tree, asked whether each category is open.
     */
    explicit ChannelItemDelegate(QTreeView* view);

    /**
     * @brief The '#' that marks a text channel, drawn rather than typed so it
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

    /** @brief Draws a thread's row indented under its channel, anything else as the theme does. */
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override;

private:
    QTreeView* view_;
};
