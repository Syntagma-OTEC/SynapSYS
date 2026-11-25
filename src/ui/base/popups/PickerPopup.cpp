/**
 * @file PickerPopup.cpp
 * @brief Implementation of PickerPopup.h.
 * @author SashexSRB
 */

#include "PickerPopup.h"

#include "src/ui/shell/PopupArea.h"

#include <QLineEdit>
#include <QPainter>
#include <QStyleOption>
#include <QVBoxLayout>

namespace synapsys::ui {

PickerPopup::PickerPopup(const QString& objectName, const QString& searchName, QWidget* parent) : FloatingPopup(parent) {
    setObjectName(objectName);
    setAttribute(Qt::WA_StyledBackground, true);

    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(10, 10, 10, 10);
    column_->setSpacing(8);
    search_ = new QLineEdit(this);
    search_->setObjectName(searchName);
    search_->setClearButtonEnabled(true);
    column_->addWidget(search_);
}

void PickerPopup::popUpOver(QWidget* button) {
    openPopup(this, button->mapToGlobal(QPoint(button->width() - width(), -height() - 4)), QRect(button->mapToGlobal(QPoint(0, 0)), button->size()));
}

void PickerPopup::paintEvent(QPaintEvent* event) {
    QStyleOption option;
    option.initFrom(this);
    QPainter painter(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
    QFrame::paintEvent(event);
}

}
