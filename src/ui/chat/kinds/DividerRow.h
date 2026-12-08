/** @file DividerRow.h @brief An event's line: its words between two lines, like a day separator, a break in the conversation. */
#pragma once

#include "src/ui/chat/kinds/MessageRowKind.h"

class DividerRow : public MessageRowKind {
public:
    int height(const UiMessageDelegate&, const QStyleOptionViewItem&, const QModelIndex&) const override { return 28; }
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};
