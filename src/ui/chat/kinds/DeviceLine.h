/** @file DeviceLine.h @brief A contact's device line: the device glyph, then who, when, and for an added one that the safety words stay. */
#pragma once

#include "src/ui/chat/kinds/MessageRowKind.h"

class DeviceLine : public MessageRowKind {
public:
    int height(const UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};
