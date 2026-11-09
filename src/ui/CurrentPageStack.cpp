#include "CurrentPageStack.h"

#include <QResizeEvent>

#include <algorithm>

namespace synapsys::ui {

CurrentPageStack::CurrentPageStack(QWidget* parent) : QStackedWidget(parent) {
    // The layout around asks again each time another page comes up.
    connect(this, &QStackedWidget::currentChanged, this, [this] { updateGeometry(); });
}

QSize CurrentPageStack::sizeHint() const {
    const QWidget* page = currentWidget();
    if (!page) return QStackedWidget::sizeHint();

    QSize hint = page->sizeHint();
    if (const int height = pageHeightForWidth(); height >= 0) hint.setHeight(height);
    return hint;
}

QSize CurrentPageStack::minimumSizeHint() const {
    const QWidget* page = currentWidget();
    if (!page) return QStackedWidget::minimumSizeHint().expandedTo(floor_);

    // A minimum set on the page itself counts instead of the one its layout works out, as a layout takes it.
    const QSize set = page->minimumSize();
    const QSize hint = page->minimumSizeHint();
    QSize needed(set.width() > 0 ? set.width() : hint.width(), set.height() > 0 ? set.height() : hint.height());

    // In a scrolling page the page on top is never squeezed under what its width takes: the page scrolls instead.
    if (const int height = pageHeightForWidth(); height >= 0) needed.setHeight(std::max(needed.height(), height));
    return needed.expandedTo(floor_);
}

void CurrentPageStack::setFloor(const QSize& floor) {
    floor_ = floor;
    updateGeometry();
}

void CurrentPageStack::setHeightByWidth(bool on) {
    byWidth_ = on;
    updateGeometry();
}

bool CurrentPageStack::hasHeightForWidth() const {
    return !byWidth_ && QStackedWidget::hasHeightForWidth();
}

void CurrentPageStack::resizeEvent(QResizeEvent* event) {
    QStackedWidget::resizeEvent(event);
    if (byWidth_ && event->size().width() != event->oldSize().width()) updateGeometry();
}

int CurrentPageStack::pageHeightForWidth() const {
    const QWidget* page = currentWidget();
    if (!byWidth_ || !page || !page->hasHeightForWidth()) return -1;
    return page->heightForWidth(width());
}

}
