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
    box.setWindowTitle(tr("messageBox.dmMode.title"));
    box.setText(tr("messageBox.dmMode.body").arg(peerDisplayName));

    QPushButton* ephemeralBtn = box.addButton(tr("label.ephemeralMode"), QMessageBox::AcceptRole);
    QPushButton* normalBtn    = box.addButton(tr("label.normalMode"),    QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();

    // Dismissing cancels rather than falling through to Normal and silently
    // sending a request.
    if (box.clickedButton() == ephemeralBtn) return DmMode::Ephemeral;
    if (box.clickedButton() == normalBtn)    return DmMode::Normal;
    return std::nullopt;
}

bool QtUserPrompts::askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) {
    QMessageBox box(parent());
    box.setWindowTitle(tr("messageBox.dmRequest.title"));
    box.setText(tr("messageBox.dmRequest.body")
        .arg(peerDisplayName,
             mode == DmMode::Ephemeral ? tr("label.ephemeralModeInline") : tr("label.normalModeInline")));

    QPushButton* acceptBtn = box.addButton(tr("label.accept"), QMessageBox::AcceptRole);
    box.addButton(tr("label.reject"), QMessageBox::RejectRole);
    box.exec();

    return box.clickedButton() == acceptBtn;
}

} // namespace synapsys::ui
