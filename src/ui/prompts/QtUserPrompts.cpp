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

std::optional<DmMode> QtUserPrompts::askDmMode(const QString& peerDisplayName) {
    QMessageBox box(parent());
    box.setWindowTitle(tr("Send Direct Message"));
    box.setText(tr("Send messages to %1 in ephemeral or normal mode?").arg(peerDisplayName));

    QPushButton* ephemeralBtn = box.addButton(tr("Ephemeral"), QMessageBox::AcceptRole);
    QPushButton* normalBtn    = box.addButton(tr("Normal"),    QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();

    // Behaviour change from the previous inline dialog: closing the window used
    // to fall through to Normal and silently send a request. Dismissing now
    // cancels.
    if (box.clickedButton() == ephemeralBtn) return DmMode::Ephemeral;
    if (box.clickedButton() == normalBtn)    return DmMode::Normal;
    return std::nullopt;
}

bool QtUserPrompts::askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) {
    QMessageBox box(parent());
    box.setWindowTitle(tr("Direct Message Request"));
    box.setText(tr("%1 has requested to send you messages in %2 mode. Accept?")
        .arg(peerDisplayName,
             mode == DmMode::Ephemeral ? tr("ephemeral") : tr("normal")));

    QPushButton* acceptBtn = box.addButton(tr("Accept"), QMessageBox::AcceptRole);
    box.addButton(tr("Reject"), QMessageBox::RejectRole);
    box.exec();

    return box.clickedButton() == acceptBtn;
}

} // namespace synapsys::ui
