#include "RemoveDeviceDialog.h"

#include "src/controllers/devices/DevicesController.h"
#include "src/network/SocketManager.h"
#include "src/crypto/PasswordPolicy.h"

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

using synapsys::controller::DevicesController;

RemoveDeviceDialog::RemoveDeviceDialog(DevicesController* devices, synapsys::network::SocketManager* socketManager,
                                       const QString& deviceId, const QString& deviceLabel, const QString& ownName,
                                       QWidget* parent)
    : PopupDialog(QStringLiteral("removeDeviceDialog"), QString(), false, parent), devices_(devices), socketManager_(socketManager), deviceId_(deviceId), deviceLabel_(deviceLabel) {
    // One call each: a device named "%2" stays a name.
    build(tr("label.removeDeviceTitle").arg(deviceLabel), tr("label.removeDeviceText").arg(deviceLabel, ownName),
          { tr("label.removeDeviceNote1").arg(ownName), tr("label.removeDeviceNote2").arg(deviceLabel),
            tr("label.removeDeviceNote3") },
          tr("button.removeDevice").arg(deviceLabel));

    // The removal's end: off the list, so the pop-up goes; or why not, said here.
    if (devices_) {
        connect(devices_, &DevicesController::removed, this, [this](const QString& id) {
            if (!busy() || id != deviceId_) return;
            done();
        });
        connect(devices_, &DevicesController::failed, this, [this](const QString& action, const QString& error) {
            if (!busy() || action != QLatin1String("remove")) return;
            refused(error);
        });
    }
}

RemoveDeviceDialog::RemoveDeviceDialog(synapsys::network::SocketManager* socketManager, PasswordStep step, QWidget* parent)
    : PopupDialog(QStringLiteral("removeDeviceDialog"), QString(), false, parent), socketManager_(socketManager), step_(std::move(step)) {
    build(step_.title, step_.text, {}, step_.button);
    ++stepsOpen_;
}

void RemoveDeviceDialog::done() {
    if (!busy()) return;
    PopupDialog::setBusy(false);
    accept();
}

void RemoveDeviceDialog::refused(const QString& error) {
    if (!busy()) return;
    setBusy(false);
    showRefusal(error);
}

void RemoveDeviceDialog::build(const QString& titleText, const QString& text, const QStringList& notes, const QString& button) {
    setTitle(titleText);
    QVBoxLayout* v = body();
    addText(text);

    // What else goes with it, as the board's three points.
    if (!notes.isEmpty()) v->addWidget(PopupDialog::notes(notes, this));

    // The password, and under it why the last try did not go through.
    auto* field = new QVBoxLayout;
    field->setSpacing(6);
    auto* name = new QLabel(tr("label.removeDevicePassword"), this);
    name->setObjectName("popupFieldName");
    password_ = new QLineEdit(this);
    password_->setObjectName("popupField");
    password_->setEchoMode(QLineEdit::Password);
    password_->setMaxLength(synapsys::utils::kPasswordMaxLength);
    password_->setFixedHeight(40);
    name->setBuddy(password_);
    field->addWidget(name);
    field->addWidget(password_);
    v->addLayout(field);

    v->addWidget(errorLabel());

    // Enter in the field removes, once a password is there: the button is greyed out until then.
    remove_ = addButtons(button);
    remove_->setEnabled(false);
    connect(remove_, &QPushButton::clicked, this, &RemoveDeviceDialog::submit);
    connect(password_, &QLineEdit::textChanged, this, [this](const QString& text) {
        remove_->setEnabled(!busy() && !text.isEmpty());
        errorLabel()->hide();
    });

    password_->setFocus();
}

RemoveDeviceDialog::~RemoveDeviceDialog() {
    if (step_.submit) --stepsOpen_;
    password_->clear();
}

void RemoveDeviceDialog::submit() {
    const QString password = password_->text();
    if (busy() || password.isEmpty() || (!devices_ && !step_.submit) || !socketManager_) return;

    setBusy(true);
    errorLabel()->hide();

    // The credential is derived off the window's thread; the pop-up may be gone by then.
    socketManager_->credentialsFor({ password }, this, [this](const QStringList& hashes) {
        if (!busy()) return;
        if (hashes.size() != 1 || hashes.at(0).isEmpty()) {
            setBusy(false);
            showRefusal(QStringLiteral("NO_CREDENTIAL"));
            return;
        }
        if (!socketManager_ || !socketManager_->isConnected()) {
            setBusy(false);
            showRefusal(QStringLiteral("DISCONNECTED"));
            return;
        }

        // A refusal comes back through failed() (or refused()), which says it here.
        if (step_.submit) step_.submit(hashes.at(0));
        else if (devices_) devices_->remove(deviceId_, hashes.at(0));
    });
}

void RemoveDeviceDialog::setBusy(bool busy) {
    PopupDialog::setBusy(busy);
    password_->setEnabled(!busy);
    remove_->setEnabled(!busy && !password_->text().isEmpty());
    if (step_.submit) remove_->setText(busy ? step_.busyButton : step_.button);
    else remove_->setText(busy ? tr("button.removingDevice") : tr("button.removeDevice").arg(deviceLabel_));
}

void RemoveDeviceDialog::showRefusal(const QString& error) {
    // The controller's codes in words; the server's own words (a wrong password) as they came.
    static const QRegularExpression code(QStringLiteral("^[A-Z_]+$"));
    QString text;
    if (error == QLatin1String("WRONG_PASSWORD"))       text = step_.submit ? tr("errorMsg.stepWrongPassword") : tr("errorMsg.removeDeviceWrongPassword");
    else if (error == QLatin1String("BUSY"))            text = tr("errorMsg.removeDeviceBusy");
    else if (error == QLatin1String("DISCONNECTED"))    text = tr("errorMsg.removeDeviceDisconnected");
    else if (error == QLatin1String("NOT_LISTED"))      text = tr("errorMsg.removeDeviceNotListed");
    else if (error == QLatin1String("NO_CREDENTIAL"))   text = tr("errorMsg.removeDeviceNoCredential");
    else if (code.match(error).hasMatch() || error.isEmpty()) text = tr("errorMsg.removeDeviceFailed").arg(error);
    else text = error;

    showError(text);
    password_->setFocus();
    password_->selectAll();
}
