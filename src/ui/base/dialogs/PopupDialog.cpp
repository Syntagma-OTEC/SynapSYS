/**
 * @file PopupDialog.cpp
 * @brief Implementation of PopupDialog.h.
 * @author SashexSRB
 */

#include "PopupDialog.h"

#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace synapsys::ui {

PopupDialog::PopupDialog(const QString& objectName, const QString& title, bool cross, QWidget* parent) : QDialog(parent) {
    setObjectName(objectName);
    setWindowTitle(title);
    setFixedWidth(kWidth);

    body_ = new QVBoxLayout(this);
    body_->setContentsMargins(16, 16, 16, 16);
    body_->setSpacing(14);

    // The title in its column, with the cross beside it when asked.
    head_ = new QHBoxLayout;
    head_->setSpacing(12);
    titles_ = new QVBoxLayout;
    titles_->setSpacing(2);
    title_ = plainLabel(new QLabel(title, this));
    title_->setObjectName(QStringLiteral("popupTitle"));
    title_->setWordWrap(true);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    titles_->addWidget(title_);
    head_->addLayout(titles_, 1);
    body_->addLayout(head_);
    if (!cross) return;

    auto* close = new QPushButton(this);
    close->setObjectName(QStringLiteral("popupClose"));
    close->setFixedSize(32, 32);
    close->setIcon(themedIcon(u"close"));
    close->setIconSize(QSize(16, 16));
    close->setToolTip(tr("button.close"));
    close->setAccessibleName(close->toolTip());
    close->setAutoDefault(false);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    head_->addWidget(close, 0, Qt::AlignTop);
}

QSize PopupDialog::sizeHint() const {
    return QSize(minimumWidth(), QDialog::sizeHint().height());
}

void PopupDialog::setTitle(const QString& text) {
    setWindowTitle(text);
    title_->setText(text);
}

QLabel* PopupDialog::addText(const QString& text) {
    auto* words = plainLabel(new QLabel(text, this));
    words->setObjectName(QStringLiteral("popupText"));
    words->setWordWrap(true);
    body_->addWidget(words);
    return words;
}

QPushButton* PopupDialog::addButtons(const QString& confirm, const QString& cancel, bool destructive, bool confirmDefault) {
    auto* row = buttons_ = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    cancel_ = new QPushButton(cancel.isEmpty() ? tr("button.cancel") : cancel, this);
    cancel_->setProperty("class", "secondary");
    cancel_->setAutoDefault(false);
    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    row->addWidget(cancel_);
    if (!confirm.isEmpty()) {
        confirm_ = new QPushButton(confirm, this);
        confirm_->setObjectName(QStringLiteral("popupConfirm"));
        if (destructive) confirm_->setProperty("class", "destructive");
        confirm_->setAutoDefault(false);
        row->addWidget(confirm_);
    }
    (confirm_ && confirmDefault ? confirm_ : cancel_)->setDefault(true);
    body_->addLayout(row);
    return confirm_;
}

QLabel* PopupDialog::errorLabel(const char* name) const {
    if (!error_) {
        error_ = plainLabel(new QLabel(const_cast<PopupDialog*>(this)));
        error_->setObjectName(QLatin1String(name));
        error_->setWordWrap(true);
        error_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        error_->hide();
    }
    return error_;
}

void PopupDialog::showError(const QString& text) {
    QLabel* line = errorLabel();
    line->setText(text);
    line->setVisible(!text.isEmpty());
    adjustSize();
}

void PopupDialog::setBusy(bool busy) {
    busy_ = busy;
    if (confirm_) confirm_->setEnabled(!busy);
}

QFrame* PopupDialog::notes(const QStringList& points, QWidget* parent) {
    auto* box = new QFrame(parent);
    box->setObjectName(QStringLiteral("popupNotes"));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(6);

    // The dot level with the first line of its point.
    for (const QString& point : points) {
        auto* line = new QHBoxLayout;
        line->setSpacing(8);
        auto* dot = new QFrame(box);
        dot->setObjectName(QStringLiteral("popupDot"));
        dot->setFixedSize(6, 6);
        auto* dotColumn = new QVBoxLayout;
        dotColumn->setContentsMargins(0, 6, 0, 0);
        dotColumn->addWidget(dot);
        dotColumn->addStretch(1);
        line->addLayout(dotColumn);
        auto* text = plainLabel(new QLabel(point, box));
        text->setObjectName(QStringLiteral("popupNote"));
        text->setWordWrap(true);
        line->addWidget(text, 1);
        v->addLayout(line);
    }
    return box;
}

}
