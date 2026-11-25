/**
 * @file FloatingPopup.cpp
 * @brief Implementation of FloatingPopup.h.
 * @author SashexSRB
 */

#include "FloatingPopup.h"

#include "src/theme/ThemeColors.h"

#include <QPainter>
#include <QPainterPath>

namespace synapsys::ui {

FloatingPopup::FloatingPopup(QWidget* parent, const char* ground, int radius) : QFrame(parent), ground_(ground), radius_(radius) {
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
}

void FloatingPopup::paintEvent(QPaintEvent* event) {
    if (ground_) {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath card;
        card.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius_, radius_);
        p.fillPath(card, colors.color(QLatin1String(ground_)));
        p.setPen(QPen(colors.color(QStringLiteral("border"))));
        p.drawPath(card);
    }
    QFrame::paintEvent(event);
}

}
