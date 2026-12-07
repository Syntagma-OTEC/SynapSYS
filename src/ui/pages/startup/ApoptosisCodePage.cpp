#include "ApoptosisCodePage.h"

#include "src/controllers/session/AuthController.h"
#include "src/network/SocketManager.h"
#include "src/ui/pages/login/ApoptosisStep.h"

#include <QCoreApplication>
#include <QPointer>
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
        *waiting = QObject::connect(&socketManager.account(), &synapsys::network::AccountSecurity::apoptosisAnswered, step,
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

ApoptosisCodePage::ApoptosisCodePage(synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, const QString& username,
                                     QWidget* parent)
    : GlowStagePage(pageKey(), synapsys::ui::Scope::Session, parent) {
    // Closed only by Finish, once the server has the code, or with the session it needs.
    step_ = new ApoptosisStep(stage());
    step_->setUp(ApoptosisStep::Occasion::NextSignIn, 0, 0, socketManager.apoptosisArmed(), username,
                 !socketManager.account().holdsApoptosisCredential());
    stageLayout()->addStretch(1);
    stageLayout()->addWidget(step_, 0, Qt::AlignHCenter);
    stageLayout()->addStretch(1);

    bindApoptosisStep(step_, socketManager, auth, [this] { requestClose(); });
}

QWidget* ApoptosisCodePage::glowCard() const {
    return step_;
}

void ApoptosisCodePage::fitCards(int room) {
    step_->fitTo(room);
}
