#include "RemoveDeviceDialog.h"

#include "src/controllers/devices/DevicesController.h"
#include "src/network/SocketManager.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/DevicePopupParts.h"
#include "src/crypto/PasswordPolicy.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

using synapsys::controller::DevicesController;

namespace {
    /** @brief The board's width of the pop-up's card: the overlay's 8 px padding and 1 px border on each side come off. */
    constexpr int kWidth = 480 - 2 * 8 - 2;
}

RemoveDeviceDialog::RemoveDeviceDialog(DevicesController* devices, synapsys::network::SocketManager* socketManager,
                                       const QString& deviceId, const QString& deviceLabel, const QString& ownName,
                                       QWidget* parent)
    : QDialog(parent), devices_(devices), socketManager_(socketManager), deviceId_(deviceId), deviceLabel_(deviceLabel) {
    // One call each: a device named "%2" stays a name.
    build(tr("label.removeDeviceTitle").arg(deviceLabel), tr("label.removeDeviceText").arg(deviceLabel, ownName),
          { tr("label.removeDeviceNote1").arg(ownName), tr("label.removeDeviceNote2").arg(deviceLabel),
            tr("label.removeDeviceNote3") },
          tr("button.removeDevice").arg(deviceLabel));

    // The removal's end: off the list, so the pop-up goes; or why not, said here.
    if (devices_) {
        connect(devices_, &DevicesController::removed, this, [this](const QString& id) {
            if (!busy_ || id != deviceId_) return;
            done();
        });
        connect(devices_, &DevicesController::failed, this, [this](const QString& action, const QString& error) {
            if (!busy_ || action != QLatin1String("remove")) return;
            refused(error);
        });
    }
}

RemoveDeviceDialog::RemoveDeviceDialog(synapsys::network::SocketManager* socketManager, PasswordStep step, QWidget* parent)
    : QDialog(parent), socketManager_(socketManager), step_(std::move(step)) {
    build(step_.title, step_.text, {}, step_.button);
    ++stepsOpen_;
}

void RemoveDeviceDialog::done() {
    if (!busy_) return;
    busy_ = false;
    accept();
}

void RemoveDeviceDialog::refused(const QString& error) {
    if (!busy_) return;
    setBusy(false);
    showError(error);
}

void RemoveDeviceDialog::build(const QString& titleText, const QString& text, const QStringList& notes, const QString& button) {
    setObjectName("removeDeviceDialog");
    setWindowTitle(titleText);
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    auto* title = synapsys::ui::plainLabel(new QLabel(windowTitle(), this));
    title->setObjectName("devicePopupTitle");
    title->setWordWrap(true);
    v->addWidget(title);

    auto* what = synapsys::ui::plainLabel(new QLabel(text, this));
    what->setObjectName("devicePopupText");
    what->setWordWrap(true);
    v->addWidget(what);

    // What else goes with it, as the board's three points.
    if (!notes.isEmpty()) v->addWidget(synapsys::ui::devicePopupNotes(notes, this));

    // The password, and under it why the last try did not go through.
    auto* field = new QVBoxLayout;
    field->setSpacing(6);
    auto* name = new QLabel(tr("label.removeDevicePassword"), this);
    name->setObjectName("devicePopupFieldName");
    password_ = new QLineEdit(this);
    password_->setObjectName("devicePopupField");
    password_->setEchoMode(QLineEdit::Password);
    password_->setMaxLength(synapsys::utils::kPasswordMaxLength);
    password_->setFixedHeight(40);
    name->setBuddy(password_);
    field->addWidget(name);
    field->addWidget(password_);
    v->addLayout(field);

    error_ = synapsys::ui::plainLabel(new QLabel(this));
    error_->setObjectName("stepError");
    error_->setWordWrap(true);
    error_->hide();
    v->addWidget(error_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    cancel_ = new QPushButton(tr("button.cancel"), this);
    cancel_->setProperty("class", "secondary");
    remove_ = new QPushButton(button, this);
    remove_->setObjectName("devicePopupConfirm");
    remove_->setEnabled(false);
    buttons->addWidget(cancel_);
    buttons->addWidget(remove_);
    v->addLayout(buttons);

    // Enter in the field removes, once a password is there: the button is greyed out until then.
    remove_->setDefault(true);
    cancel_->setAutoDefault(false);
    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    connect(remove_, &QPushButton::clicked, this, &RemoveDeviceDialog::submit);
    connect(password_, &QLineEdit::textChanged, this, [this](const QString& text) {
        remove_->setEnabled(!busy_ && !text.isEmpty());
        error_->hide();
    });

    password_->setFocus();
}

RemoveDeviceDialog::~RemoveDeviceDialog() {
    if (step_.submit) --stepsOpen_;
    password_->clear();
}

void RemoveDeviceDialog::submit() {
    const QString password = password_->text();
    if (busy_ || password.isEmpty() || (!devices_ && !step_.submit) || !socketManager_) return;

    setBusy(true);
    error_->hide();

    // The credential is derived off the window's thread; the pop-up may be gone by then.
    socketManager_->credentialsFor({ password }, this, [this](const QStringList& hashes) {
        if (!busy_) return;
        if (hashes.size() != 1 || hashes.at(0).isEmpty()) {
            setBusy(false);
            showError(QStringLiteral("NO_CREDENTIAL"));
            return;
        }
        if (!socketManager_ || !socketManager_->isConnected()) {
            setBusy(false);
            showError(QStringLiteral("DISCONNECTED"));
            return;
        }

        // A refusal comes back through failed() (or refused()), which says it here.
        if (step_.submit) step_.submit(hashes.at(0));
        else if (devices_) devices_->remove(deviceId_, hashes.at(0));
    });
}

void RemoveDeviceDialog::setBusy(bool busy) {
    busy_ = busy;
    password_->setEnabled(!busy);
    remove_->setEnabled(!busy && !password_->text().isEmpty());
    if (step_.submit) remove_->setText(busy ? step_.busyButton : step_.button);
    else remove_->setText(busy ? tr("button.removingDevice") : tr("button.removeDevice").arg(deviceLabel_));
}

void RemoveDeviceDialog::showError(const QString& error) {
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

    error_->setText(text);
    error_->show();
    password_->setFocus();
    password_->selectAll();
}
