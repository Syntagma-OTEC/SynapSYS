#include "EmojiDelegate.h"
#include "EmojiFont.h"
#include "src/ui/components/models/EmojiModel.h"
#include "src/utils/ExpressionCatalog.h"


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

    // One of the server's: its picture, as large as a written one looks.
    if (const quint64 custom = index.data(EmojiModel::CustomIdRole).toULongLong()) {
        const QRect box = option.rect.adjusted(5, 5, -5, -5);
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const QPixmap pm = synapsys::utils::ExpressionCatalog::instance().picture(custom, box.width(), ratio);
        if (!pm.isNull()) {
            const QSize shown = (pm.size() / pm.devicePixelRatio()).scaled(box.size(), Qt::KeepAspectRatio);
            painter->drawPixmap(QRect(box.center() - QPoint(shown.width() / 2 - 1, shown.height() / 2 - 1), shown), pm);
        }
        painter->restore();
        return;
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