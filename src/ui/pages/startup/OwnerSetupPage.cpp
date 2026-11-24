#include "OwnerSetupPage.h"

#include "src/network/SocketManager.h"
#include "ApoptosisCodePage.h"
#include "src/ui/pages/login/ApoptosisStep.h"
#include "src/ui/pages/login/RecoveryStep.h"

#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QVBoxLayout>

OwnerSetupPage::OwnerSetupPage(synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, const QString& username,
                               const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic,
                               QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::App, parent) {
    // Closed only by Next, once everything is saved.
    setClosable(false);
    setTitleShown(false);
    setFullWidth(true);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    // The card in the middle, scrolling when the window is shorter than it, on the page's glow.
    scroll_ = new QScrollArea(body());
    scroll_->setObjectName("loginScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->viewport()->setAutoFillBackground(false);
    auto* stage = new QWidget;
    stage->setObjectName("loginStage");
    auto* stageLayout = new QVBoxLayout(stage);
    stageLayout->setContentsMargins(32, 32, 32, 32);
    step_ = new RecoveryStep(stage);
    step_->setDetails(accountId, backupCodes, mnemonic, 2, kSteps, true);
    codeStep_ = new ApoptosisStep(stage);
    codeStep_->hide();
    stageLayout->addStretch(1);
    stageLayout->addWidget(step_, 0, Qt::AlignHCenter);
    stageLayout->addWidget(codeStep_, 0, Qt::AlignHCenter);
    stageLayout->addStretch(1);
    scroll_->setWidget(stage);
    bodyLayout->addWidget(scroll_);

    for (QScrollBar* bar : { scroll_->verticalScrollBar(), scroll_->horizontalScrollBar() })
        connect(bar, &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));

    // Step 3 in the same place: the owner's Apoptosis Code, under the password just chosen.
    connect(step_, &RecoveryStep::finished, this, [this, &socketManager, username] {
        step_->clearDetails();
        step_->hide();
        codeStep_->setUp(ApoptosisStep::Occasion::OwnerSetup, 3, kSteps, socketManager.apoptosisArmed(), username,
                         !socketManager.holdsApoptosisCredential());
        codeStep_->show();
        scroll_->verticalScrollBar()->setValue(0);
        update();
    });
    bindApoptosisStep(codeStep_, socketManager, auth, [this] { requestClose(); });
}

void OwnerSetupPage::resizeEvent(QResizeEvent* event) {
    Page::resizeEvent(event);

    // Once the page's own layout has given the scroll area its new width, and its scrollbar's
    // width kept free, so a tall step never scrolls across as well.
    QMetaObject::invokeMethod(this, [this] {
        const int room = scroll_->width() - 64 - style()->pixelMetric(QStyle::PM_ScrollBarExtent);
        step_->fitTo(room);
        codeStep_->fitTo(room);
    }, Qt::QueuedConnection);
}

void OwnerSetupPage::paintEvent(QPaintEvent*) {
    // The login page's light, behind whichever step is up.
    QWidget* shown = codeStep_->isVisible() ? static_cast<QWidget*>(codeStep_) : static_cast<QWidget*>(step_);
    paintStepGlow(this, QRect(shown->mapTo(this, QPoint(0, 0)), shown->size()));
}
