#include "RemoveDeviceDialog.h"

#include "src/controllers/devices/DevicesController.h"
#include "src/controllers/session/AuthController.h"

#include <QFrame>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

using synapsys::controller::DevicesController;

// One call each: a device named "%2" stays a name.
RemoveDeviceDialog::RemoveDeviceDialog(DevicesController* devices, synapsys::controller::AuthController* auth,
                                       const QString& deviceId, const QString& deviceLabel, const QString& ownName,
                                       QWidget* parent)
    : PasswordConfirmDialog(QStringLiteral("removeDeviceDialog"), tr("label.removeDeviceTitle").arg(deviceLabel),
                            tr("label.removeDeviceText").arg(deviceLabel, ownName), tr("label.removeDevicePassword"),
                            tr("button.removeDevice").arg(deviceLabel), false, parent),
      devices_(devices), auth_(auth), deviceId_(deviceId), deviceLabel_(deviceLabel) {
    // What else goes with it, as the board's three points.
    parts()->addWidget(notes({ tr("label.removeDeviceNote1").arg(ownName), tr("label.removeDeviceNote2").arg(deviceLabel),
                               tr("label.removeDeviceNote3") }, this));

    // The removal's end: off the list, so the pop-up goes; or why not, said here.
    if (devices_) {
        connect(devices_, &DevicesController::removed, this, [this](const QString& id) {
            if (id == deviceId_) finish();
        });
        connect(devices_, &DevicesController::failed, this, [this](const QString& action, const QString& error) {
            if (action == QLatin1String("remove")) refused(error);
        });
    }
}

RemoveDeviceDialog::RemoveDeviceDialog(synapsys::controller::AuthController* auth, PasswordStep step, QWidget* parent)
    : PasswordConfirmDialog(QStringLiteral("removeDeviceDialog"), step.title, step.text, tr("label.removeDevicePassword"),
                            step.button, false, parent),
      auth_(auth), step_(std::move(step)) {
    ++stepsOpen_;
}

RemoveDeviceDialog::~RemoveDeviceDialog() {
    if (step_.submit) --stepsOpen_;
}

void RemoveDeviceDialog::submit(const QString& password) {
    if ((!devices_ && !step_.submit) || !auth_) return refuse(QString());

    // The credential is derived off the window's thread; the pop-up may be gone by then.
    auth_->credentialsFor({ password }, this, [this](const QStringList& hashes) {
        if (!busy()) return;
        const QString credential = hashes.value(0);
        if (credential.isEmpty() || !auth_ || !auth_->connected())
            return refused(QLatin1String(credential.isEmpty() ? "NO_CREDENTIAL" : "DISCONNECTED"));

        // A refusal comes back through failed() (or refused()), which says it here.
        if (step_.submit) step_.submit(credential);
        else if (devices_) devices_->remove(deviceId_, credential);
    });
}

void RemoveDeviceDialog::setBusy(bool busy) {
    PasswordConfirmDialog::setBusy(busy);
    if (step_.submit) confirmButton()->setText(busy ? step_.busyButton : step_.button);
    else confirmButton()->setText(busy ? tr("button.removingDevice") : tr("button.removeDevice").arg(deviceLabel_));
}

void RemoveDeviceDialog::refused(const QString& error) {
    if (!busy()) return;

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
    refuse(text);
}
