#include "ApoptosisCodePage.h"

#include "src/controllers/session/AuthController.h"
#include "src/network/SocketManager.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/pages/login/ApoptosisStep.h"

#include <QCoreApplication>
#include <QPainter>
#include <QPointer>
#include <QRadialGradient>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QVBoxLayout>

#include <memory>

void bindApoptosisStep(ApoptosisStep* step, synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, std::function<void()> done) {
    // One answer per Finish: the connection is made when it is pressed and
    // gone once the server has answered it.
    auto waiting = std::make_shared<QMetaObject::Connection>();

    QObject::connect(step, &ApoptosisStep::finished, step,
                     [step, &socketManager, &auth, done, waiting](const QString& code, bool own, const QString& password) {
        step->setBusy(true);
        QObject::disconnect(*waiting);
        *waiting = QObject::connect(&socketManager, &synapsys::network::SocketManager::apoptosisAnswered, step,
                                    [step, done, waiting](bool ok, const QString& error) {
            QObject::disconnect(*waiting);
            if (!ok) {
                step->setBusy(false, error);
                return;
            }
            step->clearCode();
            done();
        });

        // A connection that ends meanwhile never answers: the step waits for Finish again.
        auto ended = std::make_shared<QMetaObject::Connection>();
        *ended = QObject::connect(&socketManager, &synapsys::network::SocketManager::connectionEnded, step,
                                  [step, waiting, ended] {
            QObject::disconnect(*ended);
            if (!*waiting) return;
            QObject::disconnect(*waiting);
            step->setBusy(false, QCoreApplication::translate("ApoptosisStep", "label.connectionEnded"));
        });
        auth.setApoptosisCode(password, code, own);
    });
}

void paintStepGlow(QWidget* page, const QRect& card) {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    QPainter p(page);
    p.fillRect(page->rect(), colors.color("bg-base"));

    QColor accent = colors.color("accent");
    QRadialGradient glow(card.center(), std::max(card.width(), card.height()) * 1.1);
    accent.setAlpha(64);
    glow.setColorAt(0.0, accent);
    accent.setAlpha(20);
    glow.setColorAt(0.55, accent);
    accent.setAlpha(0);
    glow.setColorAt(1.0, accent);
    p.fillRect(page->rect(), glow);
}

ApoptosisCodePage::ApoptosisCodePage(synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, const QString& username,
                                     QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::Session, parent) {
    // Closed only by Finish, once the server has the code, or with the session it needs.
    setClosable(false);
    setTitleShown(false);
    setFullWidth(true);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    scroll_ = new QScrollArea(body());
    scroll_->setObjectName("loginScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->viewport()->setAutoFillBackground(false);
    auto* stage = new QWidget;
    stage->setObjectName("loginStage");
    auto* stageLayout = new QVBoxLayout(stage);
    stageLayout->setContentsMargins(32, 32, 32, 32);
    step_ = new ApoptosisStep(stage);
    step_->setUp(ApoptosisStep::Occasion::NextSignIn, 0, 0, socketManager.apoptosisArmed(), username,
                 !socketManager.holdsApoptosisCredential());
    stageLayout->addStretch(1);
    stageLayout->addWidget(step_, 0, Qt::AlignHCenter);
    stageLayout->addStretch(1);
    scroll_->setWidget(stage);
    bodyLayout->addWidget(scroll_);

    for (QScrollBar* bar : { scroll_->verticalScrollBar(), scroll_->horizontalScrollBar() })
        connect(bar, &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));

    bindApoptosisStep(step_, socketManager, auth, [this] { requestClose(); });
}

void ApoptosisCodePage::resizeEvent(QResizeEvent* event) {
    Page::resizeEvent(event);

    // Once the page's own layout has given the scroll area its new width, a scrollbar's width kept free.
    QMetaObject::invokeMethod(this, [this] {
        step_->fitTo(scroll_->width() - 64 - style()->pixelMetric(QStyle::PM_ScrollBarExtent));
    }, Qt::QueuedConnection);
}

void ApoptosisCodePage::paintEvent(QPaintEvent*) {
    paintStepGlow(this, QRect(step_->mapTo(this, QPoint(0, 0)), step_->size()));
}
