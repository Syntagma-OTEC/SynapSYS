/**
 * @file PagedListPanel.cpp
 * @brief Implementation of PagedListPanel.h.
 * @author SashexSRB
 */

#include "PagedListPanel.h"

#include "EmptyState.h"

#include <QListView>
#include <QScrollBar>
#include <QVBoxLayout>

namespace synapsys::ui {

PagedListPanel::PagedListPanel(const QString& objectName, const QString& title, const QString& closeTip, QWidget* parent)
    : SidePanel(parent) {
    setObjectName(objectName);
    setTitle(title);
    setClosable(true, closeTip);

    auto* body = new QWidget(this);
    body->setObjectName(objectName + QStringLiteral("Body"));
    column_ = new QVBoxLayout(body);
    column_->setContentsMargins(12, 0, 12, 4);
    column_->setSpacing(8);

    // Centred in the panel: what is (not) here, and under it, muted, how to change that.
    empty_ = new EmptyState(objectName + QStringLiteral("Empty"), body);
    column_->addWidget(empty_, 1);

    list_ = new QListView(body);
    list_->setObjectName(objectName + QStringLiteral("List"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    column_->addWidget(list_, 1);

    // On the panel, not in boxes of their own: the theme frames lists and some labels.
    body->setStyleSheet(QStringLiteral("QLabel, #%1, #%2, #%3 { background: transparent; border: none; }")
                            .arg(body->objectName(), empty_->objectName(), list_->objectName()));
    setBody(body);

    // The next page once the end is near, one at a time.
    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || asked_ || value < list_->verticalScrollBar()->maximum() - rowStep_) return;
        asked_ = true;
        emit moreWanted();
    });
}

void PagedListPanel::showEmpty(const QString& title, const QString& hint) {
    // A lone line is a message, not a title: muted, as the hint is.
    empty_->setWords(hint.isEmpty() ? QString() : title, hint.isEmpty() ? title : hint);
    empty_->show();
    list_->hide();
}

void PagedListPanel::showRows() {
    empty_->hide();
    list_->show();
}

void PagedListPanel::hideRows() {
    empty_->hide();
    list_->hide();
}

void PagedListPanel::setMore(bool more) {
    more_ = more;
    asked_ = false;
}

}
