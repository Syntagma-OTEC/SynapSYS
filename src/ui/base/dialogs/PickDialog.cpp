/**
 * @file PickDialog.cpp
 * @brief Implementation of PickDialog.h.
 * @author SashexSRB
 */

#include "PickDialog.h"

#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/ScrolledColumn.h"

#include <QAction>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QVBoxLayout>

namespace synapsys::ui {

PickDialog::PickDialog(const QString& objectName, const QString& title, const QString& note, const QString& searchPlaceholder,
                       QWidget* parent)
    : PopupDialog(objectName, title, false, parent) {
    if (!note.isEmpty()) addText(note);
    if (searchPlaceholder.isEmpty()) return;

    search_ = new QLineEdit(this);
    search_->setPlaceholderText(searchPlaceholder);
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(200);
    search_->addAction(themedIcon(u"search"), QLineEdit::LeadingPosition);
    body()->addWidget(search_);
    search_->setFocus();
}

QVBoxLayout* PickDialog::rows() {
    if (rows_) return rows_;

    const ScrolledColumn column = scrolledColumn(this, 2);
    column.scroll->setMinimumHeight(240);
    rows_ = column.rows;
    empty_ = plainLabel(new QLabel(rows_->parentWidget()));
    empty_->setObjectName(QStringLiteral("createChannelWhere"));
    empty_->setWordWrap(true);
    empty_->hide();
    rows_->insertWidget(0, empty_);
    body()->addWidget(column.scroll, 1);
    return rows_;
}

QWidget* PickDialog::rowParent() {
    return rows()->parentWidget();
}

void PickDialog::addRow(QWidget* row) {
    rows()->insertWidget(rows()->count() - 1, row);
}

void PickDialog::clearRows() {
    // Everything between the empty line and the closing stretch.
    for (int i = rows()->count() - 2; i >= 1; --i) {
        QLayoutItem* item = rows_->takeAt(i);
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
}

void PickDialog::setEmptyText(const QString& text) {
    rows();
    empty_->setText(text);
    empty_->setVisible(!text.isEmpty());
}

}
