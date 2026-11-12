#include "ToggleSwitch.h"

#include "src/theme/ThemeColors.h"

#include <QPainter>

ToggleSwitch::ToggleSwitch(QWidget* parent) : QAbstractButton(parent) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setProperty("paintsItself", true);
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, qOverload<>(&QWidget::update));
}

void ToggleSwitch::paintEvent(QPaintEvent*) {
    const auto& theme = synapsys::theme::ThemeColors::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF track = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QColor fill = isChecked() ? theme.color(QStringLiteral("accent")) : theme.color(QStringLiteral("border-hover"));
    if (!isEnabled()) fill.setAlphaF(0.5);
    p.setPen(hasFocus() ? QPen(theme.color(QStringLiteral("text-muted")), 1) : Qt::NoPen);
    p.setBrush(fill);
    p.drawRoundedRect(track, track.height() / 2, track.height() / 2);

    // The knob: right when on, inside the track by the inset.
    const qreal inset = inset_;
    const qreal knob = height() - 2 * inset;
    const qreal x = isChecked() ? width() - inset - knob : inset;
    QColor white = theme.color(QStringLiteral("selected-text"));
    if (!isEnabled()) white.setAlphaF(0.6);
    p.setPen(Qt::NoPen);
    p.setBrush(white);
    p.drawEllipse(QRectF(x, inset, knob, knob));
}
