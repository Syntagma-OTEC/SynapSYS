/** @file CallLine.h @brief A DM call's line: the phone in the avatars' column, how it went and when; a missed one in red with Call back. */
#pragma once

#include "src/ui/chat/kinds/MessageRowKind.h"

class CallLine : public MessageRowKind {
public:
    int height(const UiMessageDelegate&, const QStyleOptionViewItem&, const QModelIndex&) const override { return 0; }
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool click(UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index, const QPoint& pos) const override;
};
