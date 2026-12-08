/** @file HubQuietRow.h @brief A hub post's quiet row, a post not shown: the board's dashed box, the shield, its words and Why?. */
#pragma once

#include "src/ui/chat/kinds/MessageRowKind.h"

#include <QRect>

class QFont;

class HubQuietRow : public MessageRowKind {
public:
    /** @return Whether a row is one ("divider-hubquiet-<seq>"). */
    static bool is(const QModelIndex& index);

    int height(const UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool click(UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index, const QPoint& pos) const override;

private:
    static QRect whyRect(const QRect& row, const QFont& font);
};
