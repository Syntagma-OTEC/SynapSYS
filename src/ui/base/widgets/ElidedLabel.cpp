#include "ElidedLabel.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QStyle>

#include <cmath>

void ElidedLabel::setFullText(const QString& text) {
    full_ = text;
    setToolTip(QString());
    updateGeometry();
    update();
}

QSize ElidedLabel::sizeHint() const {
    // Rounded up from the text's true width: rounded down, the paint cuts what was given exactly its room.
    const QMargins m = contentsMargins();
    const int text = static_cast<int>(std::ceil(QFontMetricsF(font()).horizontalAdvance(full_)));
    return QSize(text + 1 + m.left() + m.right(), QLabel::sizeHint().height());
}

QSize ElidedLabel::minimumSizeHint() const {
    return QSize(0, QLabel::minimumSizeHint().height());
}

void ElidedLabel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QString shown = fontMetrics().elidedText(full_, Qt::ElideRight, contentsRect().width());
    style()->drawItemText(&p, contentsRect(), Qt::AlignLeft | Qt::AlignVCenter, palette(), isEnabled(), shown, foregroundRole());
}
