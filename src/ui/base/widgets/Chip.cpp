/**
 * @file Chip.cpp
 * @brief Implementation of Chip.h.
 * @author SashexSRB
 */

#include "Chip.h"

#include "src/ui/base/PlainText.h"
#include "src/ui/base/Style.h"

#include <QHBoxLayout>
#include <QLabel>

namespace synapsys::ui {

Chip::Chip(const QString& text, QWidget* picture, bool clickable, QWidget* parent) : QPushButton(parent) {
    setObjectName(QStringLiteral("chip"));
    setFixedHeight(kHeight);
    setAutoDefault(false);
    if (clickable) {
        setCursor(Qt::PointingHandCursor);
    } else {
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }

    // The picture and the words, both centered on the chip's middle line.
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(picture ? 4 : 10, 0, 10, 0);
    row->setSpacing(6);
    if (picture) {
        picture->setParent(this);
        row->addWidget(picture, 0, Qt::AlignVCenter);
    }
    words_ = plainLabel(new QLabel(text, this));
    words_->setObjectName(QStringLiteral("chipText"));
    words_->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    words_->setContentsMargins(0, 0, 0, 2); // Small text reads low in its font box: lifted onto the middle line.
    words_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    row->addWidget(words_, 0, Qt::AlignVCenter);
    setAccessibleName(text);
}

QString Chip::words() const {
    return words_->text();
}

QSize Chip::sizeHint() const {
    return QSize(layout()->sizeHint().width(), kHeight);
}

void Chip::setOn(bool on) {
    setStyleProperty(this, "on", on);
}

}
