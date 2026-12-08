/** @file MessageRowKind.h @brief A row of the message list that is not a message: sized, drawn and clicked as a whole. */
#pragma once

#include <QModelIndex>
#include <QPoint>
#include <QStyleOptionViewItem>

class QPainter;
class UiMessageDelegate;

/** @brief One kind of whole row; the delegate asks it instead of laying out a message. */
class MessageRowKind {
public:
    virtual ~MessageRowKind() = default;

    /** @return Its height in @p option; 0 to be sized as a message. */
    virtual int height(const UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index) const = 0;

    /** @brief Draws it in @p option's rect. */
    virtual void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const = 0;

    /** @return Whether a left click at @p pos was taken. */
    virtual bool click(UiMessageDelegate&, const QStyleOptionViewItem&, const QModelIndex&, const QPoint&) const { return false; }
};
