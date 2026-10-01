#include "QtUserPrompts.h"

#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"

#include <QApplication>
#include <QEventLoop>
#include <QMessageBox>
#include <QPushButton>

namespace synapsys::ui {

namespace {
    /** @brief Prompts outlast the login: what they say often comes as it ends. */
    OverlayOptions promptOptions() {
        OverlayOptions options;
        options.scope = Scope::App;
        return options;
    }
}

QtUserPrompts::QtUserPrompts(QWidget* parent)
    : parent_(parent) {}

void QtUserPrompts::notice(int icon, const QString& title, const QString& body) {
    if (!parent()) return;
    showNotice(parent(), static_cast<QMessageBox::Icon>(icon), title, body, promptOptions());
}

int QtUserPrompts::ask(QMessageBox* box) {
    if (!parent()) {
        delete box;
        return 0;
    }
    int answer = 0;
    QEventLoop loop;
    // Read here, while the box is still there; it goes with its overlay.
    QObject::connect(box, &QDialog::finished, &loop, [&answer](int result) { answer = result; });
    Overlay* overlay = Overlay::open(box, parent(), promptOptions());
    QObject::connect(overlay, &Overlay::closed, &loop, &QEventLoop::quit);
    QObject::connect(overlay, &QObject::destroyed, &loop, &QEventLoop::quit);
    // A question waits for someone; the window says so if it is not in front.
    QApplication::alert(parent()->window());
    loop.exec(QEventLoop::DialogExec);
    return answer;
}

void QtUserPrompts::info(const QString& title, const QString& body) {
    notice(QMessageBox::Information, title, body);
}

void QtUserPrompts::warn(const QString& title, const QString& body) {
    notice(QMessageBox::Warning, title, body);
}

void QtUserPrompts::error(const QString& title, const QString& body) {
    notice(QMessageBox::Critical, title, body);
}

bool QtUserPrompts::confirm(const QString& title, const QString& body) {
    auto* box = new QMessageBox(QMessageBox::Question, title, body, QMessageBox::Yes | QMessageBox::No);
    box->setDefaultButton(QMessageBox::No);
    box->setEscapeButton(QMessageBox::No);
    return ask(box) == QMessageBox::Yes;
}

bool QtUserPrompts::confirmNewServerIdentity(const QString& serverName,
                                             const QString& fingerprint) {
    return confirm(
        QCoreApplication::translate("AppController", "messageBox.newServerIdentity.title"),
        QCoreApplication::translate("AppController", "messageBox.newServerIdentity.body")
            .arg(serverName, fingerprint)
    );
}

bool QtUserPrompts::askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) {
    auto* box = new QMessageBox;
    box->setWindowTitle(tr("messageBox.dmRequest.title"));
    // Only a client from before history could be switched asks for an
    // ephemeral start; everyone else starts saved and can change it later.
    box->setText(mode == DmMode::Ephemeral ? tr("messageBox.dmRequestEphemeral.body").arg(peerDisplayName)
                                           : tr("messageBox.dmRequest.body").arg(peerDisplayName));

    QPushButton* acceptBtn = box->addButton(tr("label.accept"), QMessageBox::AcceptRole);
    box->addButton(tr("label.reject"), QMessageBox::RejectRole);
    bool accepted = false;
    QObject::connect(box, &QMessageBox::buttonClicked, box, [&accepted, acceptBtn](QAbstractButton* clicked) {
        accepted = clicked == acceptBtn;
    });
    ask(box);
    return accepted;
}

} // namespace synapsys::ui
