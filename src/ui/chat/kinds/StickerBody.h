/** @file StickerBody.h @brief A sticker message: the sticker, as tall as its picture at the sticker's size, or where it was. */
#pragma once

#include "src/ui/chat/kinds/MessageBodyKind.h"

class StickerBody : public MessageBodyKind {
public:
    int height(const UiMessageDelegate& d, const MessageLayout* layout, const QModelIndex& index) const override;
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout* layout) const override;
};
