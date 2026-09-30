/**
 * @file DmConversationsDelegate.h
 * @brief Paints one conversation in the DM list: the peer's picture, name and status.
 * @author SashexSRB
 *
 * The same shape as a row of the members list: a round avatar with the
 * peer's presence set into it, their name, and their custom status beneath.
 * A conversation with unseen messages has its name in bold and a count at the
 * end of the row; a confirmed safety number shows as a tick after the name.
 */

#pragma once

#include <QStyledItemDelegate>

/**
 * @class DmConversationsDelegate
 * @brief Draws the rows of a DmConversationsModel.
 */
class DmConversationsDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    /**
     * @brief Builds the delegate.
     * @param parent Qt parent object.
     */
    explicit DmConversationsDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    /**
     * @brief Paints one conversation.
     * @param painter The painter to draw with.
     * @param option Style options for the row.
     * @param index The conversation.
     */
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /**
     * @brief Every row is the same height.
     * @param option Style options for the row.
     * @param index The conversation.
     * @return The size.
     */
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};
