#include "BusyOverlay.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"

#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QCoreApplication>
#include <QLabel>
#include <QPainter>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    /** @brief Across the spinner's ring. */
    constexpr int kSpinner = 36;
}

BusyOverlay::BusyOverlay(QWidget* target, Backdrop backdrop)
    : QWidget(target), target_(target), backdrop_(backdrop) {
    setAttribute(Qt::WA_NoSystemBackground);
    hide();

    auto* v = new QVBoxLayout(this);
    v->setAlignment(Qt::AlignCenter);
    v->setSpacing(14);
    v->addSpacing(kSpinner + 8);

    text_ = new QLabel(this);
    text_->setObjectName("memberNote");
    text_->setAlignment(Qt::AlignCenter);
    text_->setWordWrap(true);
    text_->setTextFormat(Qt::PlainText);
    text_->setMaximumWidth(420);
    v->addWidget(text_, 0, Qt::AlignHCenter);

    action_ = new QPushButton(this);
    action_->setProperty("class", "secondary");
    action_->hide();
    v->addWidget(action_, 0, Qt::AlignHCenter);

    connect(action_, &QPushButton::clicked, this, [this] { if (onAction_) onAction_(); });

    // Off while it is fully shown: the effect would draw the spinner through
    // an offscreen buffer on every turn for nothing.
    opacity_ = new QGraphicsOpacityEffect(this);
    opacity_->setEnabled(false);
    setGraphicsEffect(opacity_);

    fade_ = new QPropertyAnimation(opacity_, "opacity", this);
    fade_->setEasingCurve(QEasingCurve::OutCubic);
    connect(fade_, &QPropertyAnimation::finished, this, [this] {
        if (opacity_->opacity() <= 0.0) {
            if (!busy_) { hide(); spin_->stop(); }
        } else {
            opacity_->setEnabled(false);
        }
    });

    delay_ = new QTimer(this);
    delay_->setSingleShot(true);
    connect(delay_, &QTimer::timeout, this, &BusyOverlay::appear);

    // One turn a second, only while it shows.
    spin_ = new QVariantAnimation(this);
    spin_->setStartValue(0.0);
    spin_->setEndValue(360.0);
    spin_->setDuration(1000);
    spin_->setLoopCount(-1);
    connect(spin_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        angle_ = v.toReal();
        update(QRect(width() / 2 - kSpinner, height() / 2 - kSpinner * 2, kSpinner * 2, kSpinner * 3));
    });

    target->installEventFilter(this);
}

void BusyOverlay::start(const QString& text, int delayMs, bool fadeIn) {
    setText(text);
    if (busy_) return;

    busy_ = true;

    // Still fading out from the last time: back to fully shown.
    if (isVisible()) {
        fadeTo(1.0, 100);
        return;
    }

    fadeIn_ = fadeIn;
    fade_->stop();
    opacity_->setOpacity(1.0);
    opacity_->setEnabled(false);

    if (delayMs <= 0) appear();
    else delay_->start(delayMs);
}

void BusyOverlay::appear() {
    if (!busy_ || !target_) return;

    setGeometry(target_->rect());
    raise();
    show();
    spin_->start();

    if (fadeIn_) {
        opacity_->setOpacity(0.0);
        fadeTo(1.0, 150);
    }
}

void BusyOverlay::fadeTo(qreal to, int ms) {
    // With reduce motion on, it appears and goes at once; the ring still turns, as it shows work going on.
    if (synapsys::theme::DisplayPrefs::instance().reduceMotion()) ms = 0;
    fade_->stop();
    opacity_->setEnabled(true);
    fade_->setDuration(ms);
    fade_->setStartValue(opacity_->opacity());
    fade_->setEndValue(to);
    fade_->start();
}

void BusyOverlay::setText(const QString& text) {
    text_->setText(text);
    text_->setVisible(!text.isEmpty());
    // A wrapping label is laid out narrower than its text: one line, while it fits.
    text_->setMinimumWidth(std::min(text_->maximumWidth(), text_->fontMetrics().horizontalAdvance(text) + 2));
}

void BusyOverlay::setAction(const QString& label, std::function<void()> onClick) {
    onAction_ = std::move(onClick);
    action_->setText(label);
    action_->show();
}

void BusyOverlay::clearAction() {
    onAction_ = nullptr;
    action_->hide();
}

void BusyOverlay::stop() {
    busy_ = false;
    delay_->stop();

    if (!isVisible()) {
        fade_->stop();
        hide();
        spin_->stop();
        return;
    }

    // What it covered shows through as it goes.
    fadeTo(0.0, 250);
}

bool BusyOverlay::eventFilter(QObject* watched, QEvent* event) {
    if (watched == target_ && event->type() == QEvent::Resize) setGeometry(target_->rect());
    return QWidget::eventFilter(watched, event);
}

void BusyOverlay::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto& colours = synapsys::theme::ThemeColors::instance();

    if (backdrop_ == Backdrop::Page) {
        p.fillRect(rect(), colours.color("bg-base"));
    } else {
        // As the theme draws a panel: 8px corners and a 1px border.
        p.setPen(QPen(colours.color("border"), 1));
        p.setBrush(colours.color("bg-panel"));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    }

    // The ring sits above the text, centred on the space the layout keeps for it.
    const int textHeight = text_->isVisible() ? text_->sizeHint().height() + 14 : 0;
    const int actionHeight = action_->isVisible() ? action_->sizeHint().height() + 14 : 0;
    const int top = (height() - (kSpinner + 8 + textHeight + actionHeight)) / 2;
    const QRectF ring(width() / 2.0 - kSpinner / 2.0, top + 1.5, kSpinner - 3, kSpinner - 3);

    QColor track = colours.color("border");
    p.setPen(QPen(track, 3));
    p.drawEllipse(ring);

    p.setPen(QPen(colours.color("accent-hover"), 3, Qt::SolidLine, Qt::RoundCap));
    // Qt's angles are sixteenths of a degree, anticlockwise from three o'clock.
    p.drawArc(ring, int(-angle_ * 16), 100 * 16);
}

BusyScope::BusyScope(QWidget* target) : overlay_(new BusyOverlay(target)) {
    overlay_->start(QString(), 0, false);
    overlay_->repaint();
}

BusyScope::~BusyScope() {
    if (overlay_) overlay_->deleteLater();
}

void BusyScope::breathe() {
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers);
}
