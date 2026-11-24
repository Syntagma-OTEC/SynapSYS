/**
 * @file RowDelegate.cpp
 * @brief Implementation of RowDelegate.h.
 * @author SashexSRB
 */

#include "RowDelegate.h"

#include "src/theme/DisplayPrefs.h"

#include <QApplication>

namespace synapsys::ui {

bool RowDelegate::chosenAt(const QStyleOptionViewItem& option, const QModelIndex&) const {
    return selection_ == Selection::Chosen && (option.state & QStyle::State_Selected);
}

void RowDelegate::paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    // With reduce motion on, only the row under the pointer moves.
    const synapsys::theme::DisplayPrefs::Play play(option.state & QStyle::State_MouseOver);
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);

    // Chosen: marked as the open channel is. Otherwise the stylesheet's own item hover, never its full selected fill.
    if (chosenAt(option, index)) {
        paintChosenRow(p, QRectF(option.rect).adjusted(2, 1, -2, -1), chosenEdge());
    } else {
        QStyleOptionViewItem ground(option);
        initStyleOption(&ground, index);
        ground.text.clear();
        ground.icon = QIcon();
        // A pick list's cursor is washed as the row pointed at is.
        if (selection_ == Selection::Cursor && (ground.state & QStyle::State_Selected)) ground.state |= QStyle::State_MouseOver;
        ground.state &= ~QStyle::State_Selected;
        const QWidget* host = option.widget;
        (host ? host->style() : QApplication::style())->drawPrimitive(QStyle::PE_PanelItemViewItem, &ground, p, host);
    }

    paintRow(p, option, index);
    p->restore();
}

}
