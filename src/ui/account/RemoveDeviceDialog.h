/**
 * @file RemoveDeviceDialog.h
 * @brief "Remove <device>?": what removing a device does, and the password it takes (linked devices).
 * @author SashexSRB
 *
 * The password makes the backup codes anew on the server before anything is
 * removed, so a wrong one removes nothing and says so here. Once the codes
 * are made, the new backup codes page opens behind the pop-up, saying the
 * removed device knew the old codes' key; the pop-up closes when the device
 * is off the list, or says why it is not.
 *
 * The same password step, with words of its own, also finishes a removal a
 * recovery began to make room and makes new codes after Start over:
 * the caller says what the credential is for, and calls finish() or refused().
 */

#pragma once

#include "src/ui/base/dialogs/PasswordConfirmDialog.h"

#include <QPointer>

#include <functional>

namespace synapsys::controller { class AuthController; class DevicesController; }

/** @brief Asks for the password and removes one of the account's other devices. */
class RemoveDeviceDialog : public synapsys::ui::PasswordConfirmDialog {
    Q_OBJECT
public:
    /** @brief Builds the pop-up. */
    RemoveDeviceDialog(synapsys::controller::DevicesController* devices, synapsys::controller::AuthController* auth,
                       const QString& deviceId, const QString& deviceLabel, const QString& ownName,
                       QWidget* parent = nullptr);

    /** @brief What the password step is for, when it is not a removal from the Devices card. */
    struct PasswordStep {
        QString title;    ///< The pop-up's title.
        QString text;     ///< What the password is for.
        QString button;   ///< The confirm button.
        QString busyButton;   ///< The confirm button while the credential is at work.
        std::function<void(const QString& credential)> submit;   ///< Takes the credential; finish() or refused() follows.
    };

    /** @brief Builds the password step alone. */
    RemoveDeviceDialog(synapsys::controller::AuthController* auth, PasswordStep step, QWidget* parent = nullptr);

    ~RemoveDeviceDialog() override;

    /** @return Whether a password step of its own (not a removal from the Devices card) is open: it says its refusals. */
    static bool stepOpen() { return stepsOpen_ > 0; }

    /** @brief It did not go: @p error as DevicesController::failed() says it, or the server's own words, under the field. */
    void refused(const QString& error);

    /** @brief The confirm button says the removal is under way while it is. */
    void setBusy(bool busy) override;

protected:
    /** @brief Derives the credential, then removes the device or hands it to the step. */
    void submit(const QString& password) override;

private:
    QPointer<synapsys::controller::DevicesController> devices_;
    QPointer<synapsys::controller::AuthController> auth_;
    QString deviceId_;
    QString deviceLabel_;
    PasswordStep step_;

    /** @brief Password steps open (stepOpen()). */
    static inline int stepsOpen_ = 0;
};
