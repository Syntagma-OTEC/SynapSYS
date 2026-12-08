/** @file ForwardBox.h @brief A forward's box round its copy: the line saying where it came from and its link, or a saved note's head. */
#pragma once

#include "src/ui/chat/UiMessageDelegate.h"

class ForwardBox {
public:
    static constexpr int kPadX = 12;   ///< Inside its sides.
    static constexpr int kMaxW = 600;  ///< The box, at most.

    /** @brief How much it adds over and under its copy, both 0 for any other message, and where the copy starts inside it. */
    struct Frame { int head = 0; int foot = 0; QPoint inset() const { return head > 0 ? QPoint(kPadX, head) : QPoint(); } };

    /** @return Whether a row is drawn as a forward, in a box under where it came from. */
    static bool is(const QModelIndex& index);

    static Frame frame(const QModelIndex& index, const QFont& font);  ///< See Frame.

    /** @return Where its "Go to the message" or Jump is on screen; null when it has none or leads nowhere. */
    static QRect linkOnScreen(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index);

    /** @brief Paints the box, the line saying where it came from, and its link. */
    static void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, const MessageLayout* layout);

private:
    static QRect box(const UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index, const MessageLayout* layout);  ///< On the row; null for others.
    static void savedHead(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& box,
                          const QVariantMap& source, const UiMessageDelegate::ForwardSource& from);  ///< Where from, its Jump, and who wrote it.
    static void link(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& at,
                     Qt::Alignment align, const QString& words);  ///< Its link, underlined while pointed at.
};
