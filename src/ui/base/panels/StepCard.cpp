#include "StepCard.h"

#include <QEvent>
#include <QLayout>

#include <algorithm>

namespace synapsys::ui {

StepCard::StepCard(int minWidth, int maxWidth, QWidget* parent) : QFrame(parent), minWidth_(minWidth), maxWidth_(maxWidth) {
    setMaximumWidth(maxWidth);
}

void StepCard::fitTo(int available) {
    setFixedWidth(std::clamp(available, minWidth_, maxWidth_));
    refit();
}

void StepCard::refit() {
    // Set here rather than left to the page, which may have measured the card before its width and fonts were final.
    if (!layout() || width() <= 0) return;
    const int need = layout()->totalHeightForWidth(width());
    if (need > 0 && need != height()) setFixedHeight(need);
}

bool StepCard::event(QEvent* event) {
    const bool result = QFrame::event(event);
    if (event->type() == QEvent::LayoutRequest) refit();
    return result;
}

void StepCard::showEvent(QShowEvent* event) {
    QFrame::showEvent(event);
    refit();
}

}
