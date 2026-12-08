/** @file MessageBodyKind.h @brief What a message shows under its head (its words, a poll's or a form's card, a reflex's post, a sticker): sized, drawn and clicked by its kind. */
#pragma once

#include <QModelIndex>
#include <QPoint>
#include <QRect>
#include <QStyleOptionViewItem>
#include <QVector>

class QPainter;
class UiMessageDelegate;
struct MessageLayout;

class MessageBodyKind {
public:
    virtual ~MessageBodyKind() = default;

    /** @return How tall it is, laid out as @p layout. */
    virtual int height(const UiMessageDelegate& d, const MessageLayout* layout, const QModelIndex& index) const = 0;

    /** @brief Draws it from the content's origin in @p option. */
    virtual void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout* layout) const = 0;

    /** @return Its parts that answer the pointer, on screen in a row at @p itemRect, for the hover to follow. */
    virtual QVector<QRect> parts(const UiMessageDelegate&, const QRect&, const QModelIndex&) const { return {}; }

    /** @return Which of its parts a click at @p pos would press, in a row at @p itemRect; -1 for none. */
    virtual int partAt(const UiMessageDelegate&, const QRect&, const QModelIndex&, const QPoint&) const { return -1; }

    /** @brief Presses @p part, as partAt() named it. */
    virtual void press(UiMessageDelegate&, const QStyleOptionViewItem&, const QModelIndex&, int) const {}
};
