#include "QtUserPrompts.h"

#include <QMessageBox>
#include <QPushButton>

namespace synapsys::ui {

QtUserPrompts::QtUserPrompts(QWidget* parent)
    : parent_(parent) {}

void QtUserPrompts::info(const QString& title, const QString& body) {
    QMessageBox::information(parent(), title, body);
}

void QtUserPrompts::warn(const QString& title, const QString& body) {
    QMessageBox::warning(parent(), title, body);
}

void QtUserPrompts::error(const QString& title, const QString& body) {
    QMessageBox::critical(parent(), title, body);
}

bool QtUserPrompts::confirm(const QString& title, const QString& body) {
    return QMessageBox::question(parent(), title, body) == QMessageBox::Yes;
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
    QMessageBox box(parent());
    box.setWindowTitle(tr("messageBox.dmRequest.title"));
    // Only a client from before history could be switched asks for an
    // ephemeral start; everyone else starts saved and can change it later.
    box.setText(mode == DmMode::Ephemeral ? tr("messageBox.dmRequestEphemeral.body").arg(peerDisplayName)
                                          : tr("messageBox.dmRequest.body").arg(peerDisplayName));

    QPushButton* acceptBtn = box.addButton(tr("label.accept"), QMessageBox::AcceptRole);
    box.addButton(tr("label.reject"), QMessageBox::RejectRole);
    box.exec();

    return box.clickedButton() == acceptBtn;
}

} // namespace synapsys::ui
