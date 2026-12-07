#include "OwnerSetupPage.h"

#include "src/network/SocketManager.h"
#include "ApoptosisCodePage.h"
#include "src/ui/pages/login/ApoptosisStep.h"
#include "src/ui/pages/login/RecoveryStep.h"

#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

OwnerSetupPage::OwnerSetupPage(synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, const QString& username,
                               const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic,
                               QWidget* parent)
    : GlowStagePage(pageKey(), synapsys::ui::Scope::App, parent) {
    // Closed only by Next, once everything is saved.
    step_ = new RecoveryStep(stage());
    step_->setDetails(accountId, backupCodes, mnemonic, 2, kSteps, true);
    codeStep_ = new ApoptosisStep(stage());
    codeStep_->hide();
    stageLayout()->addStretch(1);
    stageLayout()->addWidget(step_, 0, Qt::AlignHCenter);
    stageLayout()->addWidget(codeStep_, 0, Qt::AlignHCenter);
    stageLayout()->addStretch(1);

    // Step 3 in the same place: the owner's Apoptosis Code, under the password just chosen.
    connect(step_, &RecoveryStep::finished, this, [this, &socketManager, username] {
        step_->clearDetails();
        step_->hide();
        codeStep_->setUp(ApoptosisStep::Occasion::OwnerSetup, 3, kSteps, socketManager.apoptosisArmed(), username,
                         !socketManager.account().holdsApoptosisCredential());
        codeStep_->show();
        scroll()->verticalScrollBar()->setValue(0);
        update();
    });
    bindApoptosisStep(codeStep_, socketManager, auth, [this] { requestClose(); });
}

QWidget* OwnerSetupPage::glowCard() const {
    return codeStep_->isVisible() ? static_cast<QWidget*>(codeStep_) : static_cast<QWidget*>(step_);
}

void OwnerSetupPage::fitCards(int room) {
    step_->fitTo(room);
    codeStep_->fitTo(room);
}
