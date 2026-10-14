#include "ElidedLabel.h"

#include <QPainter>
#include <QStyle>

void ElidedLabel::setFullText(const QString& text) {
    full_ = text;
    setToolTip(QString());
    updateGeometry();
    update();
}

QSize ElidedLabel::sizeHint() const {
    const QMargins m = contentsMargins();
    return QSize(fontMetrics().horizontalAdvance(full_) + m.left() + m.right(), QLabel::sizeHint().height());
}

QSize ElidedLabel::minimumSizeHint() const {
    return QSize(0, QLabel::minimumSizeHint().height());
}

void ElidedLabel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QString shown = fontMetrics().elidedText(full_, Qt::ElideRight, contentsRect().width());
    style()->drawItemText(&p, contentsRect(), Qt::AlignLeft | Qt::AlignVCenter, palette(), isEnabled(), shown, foregroundRole());
}
