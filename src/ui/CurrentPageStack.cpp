#include "CurrentPageStack.h"

namespace synapsys::ui {

CurrentPageStack::CurrentPageStack(QWidget* parent) : QStackedWidget(parent) {
    // The layout around asks again each time another page comes up.
    connect(this, &QStackedWidget::currentChanged, this, [this] { updateGeometry(); });
}

QSize CurrentPageStack::sizeHint() const {
    const QWidget* page = currentWidget();
    return page ? page->sizeHint() : QStackedWidget::sizeHint();
}

QSize CurrentPageStack::minimumSizeHint() const {
    const QWidget* page = currentWidget();
    if (!page) return QStackedWidget::minimumSizeHint().expandedTo(floor_);

    // A minimum set on the page itself counts instead of the one its layout works out, as a layout takes it.
    const QSize set = page->minimumSize();
    const QSize hint = page->minimumSizeHint();
    const QSize needed(set.width() > 0 ? set.width() : hint.width(), set.height() > 0 ? set.height() : hint.height());
    return needed.expandedTo(floor_);
}

void CurrentPageStack::setFloor(const QSize& floor) {
    floor_ = floor;
    updateGeometry();
}

}
