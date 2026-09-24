/**
* @file EmojiDelegate.h
 * @brief Item delegate that paints emoji glyphs using the system emoji font.
 * @author SashexSRB
 */

#pragma once

#include <QStyledItemDelegate>
#include <QFont>

/**
 * @class EmojiDelegate
 * @brief Draws one emoji cell in the picker's grid.
 */
class EmojiDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    /**
     * @brief Builds the delegate and resolves the system emoji font.
     * @param parent Qt parent object.
     */
    explicit EmojiDelegate(QObject *parent = nullptr);

    /**
     * @brief Paints one emoji, centred in its cell.
     * @param painter The painter to draw with.
     * @param option Style options for the cell.
     * @param index The emoji being drawn.
     */
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

    /**
     * @brief The fixed size of one grid cell.
     * @param option Style options for the cell.
     * @param index The emoji being measured.
     * @return The cell size.
     */
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override;

private:
    /** @brief The system emoji font glyphs are painted in. */
    QFont emojiFont;

    /** @brief Edge length of one grid cell, in pixels. */
    static constexpr int cellSize = 36;
};