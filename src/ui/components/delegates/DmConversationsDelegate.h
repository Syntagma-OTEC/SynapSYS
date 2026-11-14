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

#include <functional>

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

    /**
     * @brief Which conversations are muted: drawn dimmed, with a crossed bell; the unread count keeps full strength.
     * @param test Given the other person's id, whether their DMs are muted; empty for none.
     */
    void setMutedTest(std::function<bool(const QString&)> test) { mutedTest_ = std::move(test); }

    /** @brief What a linked server's person's row says under the name (17g-2b), in place of the usual line. */
    struct RowLine {
        QString text;          ///< Empty for the usual line.
        bool warning = false;  ///< Drawn in the warning color ("Waiting for kestrel · 1").
    };

    /** @brief Where a linked server's person's row line comes from; empty for none. */
    void setRowLine(std::function<RowLine(const QString&)> line) { rowLine_ = std::move(line); }

    /** @brief Where a linked server's person's server alias comes from, for the badge on their picture; empty for none. */
    void setServerOf(std::function<QString(const QString&)> serverOf) { serverOf_ = std::move(serverOf); }

    /** @brief Where a linked server's person's picture hash comes from (17g-3); empty for none. */
    void setPictureOf(std::function<QString(const QString&)> pictureOf) { pictureOf_ = std::move(pictureOf); }

private:
    std::function<bool(const QString&)> mutedTest_;
    std::function<RowLine(const QString&)> rowLine_;
    std::function<QString(const QString&)> serverOf_;
    std::function<QString(const QString&)> pictureOf_;
};
