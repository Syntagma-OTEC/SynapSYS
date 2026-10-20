#include "PageShade.h"

#include <QMouseEvent>
#include <QPainter>

namespace synapsys::ui {

PageShade::PageShade(QWidget* page) : QWidget(page) {
    // Painted here; the stylesheet's page colour on every widget would make it opaque.
    setObjectName(QStringLiteral("pageShade"));
    hide();
}

void PageShade::cover(QWidget* column) {
    setGeometry(parentWidget()->rect());
    show();
    raise();
    column->raise();
}

void PageShade::paintEvent(QPaintEvent*) {
    QPainter(this).fillRect(rect(), QColor(0, 0, 0, 120));
}

void PageShade::mousePressEvent(QMouseEvent* event) {
    event->accept();
    emit clicked();
}

}
