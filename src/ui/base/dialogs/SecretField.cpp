/**
 * @file SecretField.cpp
 * @brief Implementation of SecretField.h.
 * @author SashexSRB
 */

#include "SecretField.h"

#include "src/crypto/PasswordPolicy.h"

#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>

namespace synapsys::ui {

SecretField::SecretField(const QString& label, QWidget* parent, Look look) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    // Never squeezed: a pop-up too tall for the window scrolls instead.
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    label_ = new QLabel(label, this);
    edit_ = new QLineEdit(this);
    edit_->setEchoMode(QLineEdit::Password);
    edit_->setMaxLength(synapsys::utils::kPasswordMaxLength);
    label_->setBuddy(edit_);
    if (look == Look::Page) {
        label_->setProperty("class", "fieldLabel");
    } else {
        label_->setObjectName(QStringLiteral("popupFieldName"));
        edit_->setObjectName(QStringLiteral("popupField"));
        edit_->setFixedHeight(40);
    }
    v->addWidget(label_);
    v->addWidget(edit_);
}

QString SecretField::text() const {
    return edit_->text();
}

void SecretField::clear() {
    // setText drops the undo history with the text: nothing typed is left to bring back.
    edit_->setText(QString());
}

void SecretField::hideEvent(QHideEvent* event) {
    // Not when the window is minimized: only a pop-up closing or a page going.
    if (!event->spontaneous()) clear();
    QWidget::hideEvent(event);
}

}
