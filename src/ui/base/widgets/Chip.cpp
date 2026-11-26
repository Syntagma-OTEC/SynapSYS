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
    setAccessibleName(text);
    if (clickable) {
        setCursor(Qt::PointingHandCursor);
    } else {
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }
    if (!picture) {
        setText(literalMnemonic(text));
        return;
    }

    setStyleProperty(this, "picture", true);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(4, 0, 10, 0);
    row->setSpacing(6);
    picture->setParent(this);
    row->addWidget(picture, 0, Qt::AlignVCenter);
    words_ = plainLabel(new QLabel(text, this));
    words_->setObjectName(QStringLiteral("chipText"));
    words_->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    words_->setContentsMargins(0, 0, 0, 2); // Small text reads low in its font box: lifted onto the middle line.
    words_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    row->addWidget(words_, 0, Qt::AlignVCenter);
}

Chip* Chip::choice(const QString& text, QWidget* parent) {
    auto* chip = new Chip(text, nullptr, true, parent);
    chip->setCheckable(true);
    return chip;
}

Chip* Chip::status(const QString& text, Tone tone, QWidget* parent) {
    auto* chip = new Chip(text, nullptr, false, parent);
    chip->setFixedHeight(kStatusHeight);
    setStyleProperty(chip, "status", true);
    chip->setTone(tone);
    return chip;
}

QString Chip::words() const {
    return words_ ? words_->text() : text();
}

QSize Chip::sizeHint() const {
    return QSize(words_ ? layout()->sizeHint().width() : QPushButton::sizeHint().width(), maximumHeight());
}

void Chip::setOn(bool on) {
    setStyleProperty(this, "on", on);
}

void Chip::setTone(Tone tone) {
    setStyleProperty(this, "tone", toneName(tone));
}

}
