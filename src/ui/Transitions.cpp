#include "Transitions.h"

#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QPropertyAnimation>
#include <QWidget>

namespace synapsys::ui {

void crossFade(QWidget* host, int ms) {
    if (!host || !host->isVisible() || host->size().isEmpty() || ms <= 0) return;

    auto* cover = new QLabel(host);
    cover->setPixmap(host->grab());
    cover->setGeometry(host->rect());
    cover->setAttribute(Qt::WA_TransparentForMouseEvents);
    cover->raise();
    cover->show();

    auto* opacity = new QGraphicsOpacityEffect(cover);
    opacity->setOpacity(1.0);
    cover->setGraphicsEffect(opacity);
    auto* fade = new QPropertyAnimation(opacity, "opacity", cover);
    fade->setDuration(ms);
    fade->setStartValue(1.0);
    fade->setEndValue(0.0);
    fade->setEasingCurve(QEasingCurve::OutCubic);
    QObject::connect(fade, &QPropertyAnimation::finished, cover, &QObject::deleteLater);
    fade->start();
}

}
