/**
* @file EmojiDelegate.h
 * @brief Item delegate that paints emoji glyphs using the system emoji font.
 * @author SashexSRB
 */

#pragma once

#include <QStyledItemDelegate>
#include <QFont>

class EmojiDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    explicit EmojiDelegate(QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override;

private:
    QFont emojiFont;
    static constexpr int cellSize = 36;
};