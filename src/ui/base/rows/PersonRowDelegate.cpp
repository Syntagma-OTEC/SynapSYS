/**
 * @file PersonRowDelegate.cpp
 * @brief Implementation of PersonRowDelegate.h.
 * @author SashexSRB
 */

#include "PersonRowDelegate.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/Typography.h"

#include <QPainter>

namespace synapsys::ui {

QSize PersonRowDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const {
    return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
}

QRect PersonRowDelegate::pictureRect(const QRect& row) {
    return QRect(row.left() + 10, row.top() + (row.height() - kPicture) / 2, kPicture, kPicture);
}

int PersonRowDelegate::paintLines(QPainter* p, const QRect& row, int x, int width, const QString& name, const QFont& nameFont,
                                  const QColor& nameColor, const QString& second, const QColor& secondColor, int secondWidth) {
    // A name on its own sits in the middle of the row.
    const QFontMetrics nfm(nameFont);
    const QFont secondFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, nameFont);
    const QFontMetrics sfm(secondFont);
    const int top = row.top() + (row.height() - (second.isEmpty() ? nfm.height() : nfm.height() + sfm.height())) / 2;

    p->setFont(nameFont);
    p->setPen(nameColor);
    p->drawText(QRect(x, top, width, nfm.height()), Qt::AlignLeft | Qt::AlignVCenter, nfm.elidedText(name, Qt::ElideRight, width));
    if (!second.isEmpty()) {
        p->setFont(secondFont);
        p->setPen(secondColor);
        const int w = secondWidth < 0 ? width : secondWidth;
        p->drawText(QRect(x, top + nfm.height(), w, sfm.height()), Qt::AlignLeft | Qt::AlignVCenter, sfm.elidedText(second, Qt::ElideRight, w));
    }
    return top;
}

}
