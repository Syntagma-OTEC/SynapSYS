#include "CallControlBar.h"

#include "StreamPaint.h"
#include "src/ui/base/Icons.h"

#include <QHBoxLayout>
#include <QStyle>
#include <QToolButton>

using namespace streampaint;

namespace {
    QToolButton* button(QWidget* parent, const char* name, int size, int icon, QStringView glyph, const char* tip) {
        auto* b = new QToolButton(parent);
        b->setObjectName(QString::fromLatin1(name));
        b->setFixedSize(size, size);
        b->setIconSize(QSize(icon, icon));
        b->setIcon(synapsys::ui::themedIcon(glyph));
        b->setToolTip(t(tip));
        b->setAccessibleName(t(tip));
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }

    void repolish(QToolButton* b) {
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
}

CallControlBar::CallControlBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("callControls"));
    row_ = new QHBoxLayout(this);
    row_->setContentsMargins(0, 0, 0, 0);
    row_->setSpacing(10);
    auto control = [&](QStringView glyph, const char* tip, void (CallControlBar::*signal)()) {
        QToolButton* b = button(this, "streamControl", kControl, kControlIcon, glyph, tip);
        connect(b, &QToolButton::clicked, this, signal);
        row_->addWidget(b);
        return b;
    };
    share_ = control(u"screen-share", "tooltip.streamShareScreen", &CallControlBar::shareClicked);
    camera_ = control(u"camera-off", "tooltip.streamCamera", &CallControlBar::cameraClicked);
    mic_ = control(u"mic", "tooltip.streamMicrophone", &CallControlBar::microphoneClicked);
    deafen_ = control(u"headphones", "tooltip.streamDeafen", &CallControlBar::deafenClicked);
    leave_ = control(u"hangup", "tooltip.streamLeave", &CallControlBar::leaveClicked);
    leave_->setProperty("danger", true);
    leave_->setIcon(synapsys::ui::tintedIcon(u"hangup", QStringLiteral("selected-text")));

    extras_ = new QWidget(parent);
    extras_->setObjectName(QStringLiteral("callExtras"));
    auto* extras = new QHBoxLayout(extras_);
    extras->setContentsMargins(0, 0, 0, 0);
    extras->setSpacing(2);
    auto extra = [&](QStringView glyph, const char* tip, void (CallControlBar::*signal)()) {
        QToolButton* b = button(extras_, "streamExtra", 36, 20, glyph, tip);
        connect(b, &QToolButton::clicked, this, signal);
        extras->addWidget(b);
        return b;
    };
    popOut_ = extra(u"pop-out", "tooltip.streamPopOut", &CallControlBar::popOutClicked);
    theatre_ = extra(u"theatre", "tooltip.streamTheatre", &CallControlBar::theatreClicked);
    fullScreen_ = extra(u"fullscreen", "tooltip.streamFullScreen", &CallControlBar::fullScreenClicked);
    extra(u"gear", "tooltip.streamSettings", &CallControlBar::settingsClicked);
}

void CallControlBar::setState(const State& s) {
    // On: the light fill; the microphone shows itself off while muted or only watching.
    auto set = [](QToolButton* b, bool on, QStringView icon, bool enabled) {
        b->setProperty("on", on);
        b->setIcon(on ? synapsys::ui::tintedIcon(icon, QStringLiteral("bg-base")) : synapsys::ui::themedIcon(icon));
        b->setEnabled(enabled);
        repolish(b);
    };
    set(share_, s.sharing, u"screen-share", s.canShare || s.sharing);
    set(camera_, s.camera, s.camera ? u"camera" : u"camera-off", s.canCamera || s.camera);
    set(mic_, false, !s.inVoice || s.muted || s.deafened ? u"mic-off" : u"mic", s.canSpeak);
    set(deafen_, s.deafened, s.deafened ? u"headphones-off" : u"headphones", true);
    mic_->setToolTip(s.inVoice ? t("tooltip.streamMicrophone") : t("tooltip.streamJoinVoice"));
    leave_->setToolTip(s.leaveTip.isEmpty() ? t("tooltip.streamLeave") : s.leaveTip);
    leave_->setAccessibleName(leave_->toolTip());
    theatre_->setProperty("on", s.theatre);
    theatre_->setToolTip(s.theatre ? t("tooltip.streamTheatreOff") : t("tooltip.streamTheatre"));
    repolish(theatre_);

    // Always clickable: with nothing to open, a click says why rather than a grey button saying nothing.
    popOut_->setToolTip(s.canPopOut ? t("tooltip.streamPopOut") : t("tooltip.streamPopOutNone"));
    fullScreen_->setToolTip(s.canPopOut ? t("tooltip.streamFullScreen") : t("tooltip.streamFullScreenNone"));
}

void CallControlBar::showWindowButtons(bool popOut, bool theatre) {
    popOut_->setVisible(popOut);
    fullScreen_->setVisible(popOut);
    theatre_->setVisible(theatre);
}

void CallControlBar::insertBeforeLeave(QWidget* widget) {
    row_->insertWidget(row_->indexOf(leave_), widget);
}

QWidget* CallControlBar::shareButton() const {
    return share_;
}

QWidget* CallControlBar::cameraButton() const {
    return camera_;
}
