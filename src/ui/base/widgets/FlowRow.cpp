#include "FlowRow.h"

#include "FlowLayout.h"

#include <QEvent>

FlowRow::FlowRow(QWidget* parent, int spacing) : QWidget(parent) {
    flow_ = new FlowLayout(this, spacing);
    flow_->setContentsMargins(0, 0, 0, 0);
}

void FlowRow::addWidget(QWidget* widget) {
    flow_->addWidget(widget);
}

void FlowRow::setLineAlignment(Qt::Alignment alignment) {
    flow_->setLineAlignment(alignment);
}

void FlowRow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitHeight();
}

bool FlowRow::event(QEvent* event) {
    const bool handled = QWidget::event(event);
    if (event->type() == QEvent::LayoutRequest) fitHeight();
    return handled;
}

void FlowRow::fitHeight() {
    const int lines = flow_->heightForWidth(width());
    if (lines > 0 && lines != minimumHeight()) setMinimumHeight(lines);
}
