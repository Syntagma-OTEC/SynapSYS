#include "src/ui/components/delegates/EmojiDelegate.h"
#include "src/ui/components/models/EmojiModel.h"
#include "src/ui/components/elements/EmojiPicker/EmojiFont.h"

#include <QPainter>

EmojiDelegate::EmojiDelegate(QObject *parent)
    : QStyledItemDelegate(parent), emojiFont(EmojiFont::font(20)) {
}

void EmojiDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                           const QModelIndex &index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    if (option.state & QStyle::State_MouseOver) {
        painter->fillRect(option.rect, option.palette.color(QPalette::AlternateBase));
    }
    if (option.state & QStyle::State_Selected) {
        painter->fillRect(option.rect, option.palette.color(QPalette::Highlight).lighter(160));
    }

    painter->setFont(emojiFont);
    painter->drawText(option.rect, Qt::AlignCenter,
                       index.data(EmojiModel::GlyphRole).toString());

    painter->restore();
}

QSize EmojiDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const {
    Q_UNUSED(option);
    Q_UNUSED(index);
    return QSize(cellSize, cellSize);
}