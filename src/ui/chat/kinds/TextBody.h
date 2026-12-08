/** @file TextBody.h @brief A message's words: its document, a long post's up to its fold; none for only pictures or files. */
#pragma once

#include "src/ui/chat/kinds/MessageBodyKind.h"

class TextBody : public MessageBodyKind {
public:
    int height(const UiMessageDelegate& d, const MessageLayout* layout, const QModelIndex& index) const override;
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout* layout) const override;
};
