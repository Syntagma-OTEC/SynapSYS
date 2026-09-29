#include "QtUserPrompts.h"

#include <QMessageBox>
#include <QVBoxLayout>
#include <QLabel>
#include <QHBoxLayout>
#include <QDialog>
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
    // A plain dialog rather than a QMessageBox: the style lays message-box
    // buttons out by role, which put Cancel between the two choices.
    QDialog box(parent());
    box.setWindowTitle(tr("messageBox.dmMode.title"));
    auto* layout = new QVBoxLayout(&box);
    auto* text = new QLabel(tr("messageBox.dmMode.body").arg(peerDisplayName), &box);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* normalBtn    = new QPushButton(tr("label.normalMode"), &box);
    auto* ephemeralBtn = new QPushButton(tr("label.ephemeralMode"), &box);
    auto* cancelBtn    = new QPushButton(tr("label.cancelButton"), &box);
    normalBtn->setDefault(true);
    buttons->addWidget(normalBtn);
    buttons->addWidget(ephemeralBtn);
    buttons->addWidget(cancelBtn);
    layout->addLayout(buttons);

    std::optional<DmMode> chosen;
    QObject::connect(normalBtn,    &QPushButton::clicked, &box, [&] { chosen = DmMode::Normal;    box.accept(); });
    QObject::connect(ephemeralBtn, &QPushButton::clicked, &box, [&] { chosen = DmMode::Ephemeral; box.accept(); });
    QObject::connect(cancelBtn,    &QPushButton::clicked, &box, &QDialog::reject);
    box.exec();

    // Dismissing cancels rather than falling through to Normal and silently
    // sending a request.
    return chosen;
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
