#include "Transitions.h"
#include "src/theme/DisplayPrefs.h"

#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QPropertyAnimation>
#include <QWidget>

namespace synapsys::ui {

    CrossFade::CrossFade(QWidget* host, int ms) : host_(host), ms_(ms) {
        // With reduce motion on, the new page is simply there.
        if (synapsys::theme::DisplayPrefs::instance().reduceMotion()) ms_ = 0;
        if (host && host->isVisible() && !host->size().isEmpty() && ms_ > 0) before_ = host->grab();
    }

    CrossFade::~CrossFade() {
        if (!host_ || before_.isNull() || !host_->isVisible()) return;

        auto* cover = new QLabel(host_);
        cover->setPixmap(before_);
        cover->setGeometry(host_->rect());
        cover->setAttribute(Qt::WA_TransparentForMouseEvents);
        cover->show();
        cover->raise();

        auto* opacity = new QGraphicsOpacityEffect(cover);
        opacity->setOpacity(1.0);
        cover->setGraphicsEffect(opacity);

        auto* fade = new QPropertyAnimation(opacity, "opacity", cover);
        fade->setDuration(ms_);
        fade->setStartValue(1.0);
        fade->setEndValue(0.0);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        QObject::connect(fade, &QPropertyAnimation::finished, cover, &QObject::deleteLater);
        fade->start();
    }

}
