/**
 * @file EmptyState.cpp
 * @brief Implementation of EmptyState.h.
 * @author SashexSRB
 */

#include "EmptyState.h"

#include "src/ui/base/PlainText.h"

#include <QLabel>
#include <QPixmap>
#include <QVBoxLayout>

namespace synapsys::ui {

EmptyState::EmptyState(const QString& objectName, QWidget* parent) : QWidget(parent) {
    setObjectName(objectName);
    setProperty("emptyState", true);

    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(16, 24, 16, 24);
    column_->setSpacing(8);
    column_->addStretch(1);

    icon_ = new QLabel(this);
    icon_->setObjectName(QStringLiteral("emptyIcon"));
    icon_->setAlignment(Qt::AlignCenter);
    icon_->hide();
    column_->addWidget(icon_, 0, Qt::AlignHCenter);

    title_ = plainLabel(new QLabel(this));
    title_->setObjectName(QStringLiteral("emptyTitle"));
    hint_ = plainLabel(new QLabel(this));
    hint_->setObjectName(QStringLiteral("emptyHint"));
    for (QLabel* words : { title_, hint_ }) {
        words->setWordWrap(true);
        words->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        words->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        column_->addWidget(words);
    }
    column_->addStretch(1);
}

void EmptyState::setWords(const QString& title, const QString& hint) {
    title_->setText(title);
    title_->setVisible(!title.isEmpty());
    hint_->setText(hint);
    hint_->setVisible(!hint.isEmpty());
}

void EmptyState::setIcon(const QPixmap& icon, int box) {
    icon_->setFixedSize(box, box);
    icon_->setPixmap(icon);
    icon_->setVisible(!icon.isNull());
}

void EmptyState::addBelow(QWidget* widget) {
    column_->insertWidget(column_->count() - 1, widget, 0, Qt::AlignHCenter);
}

}
