/**
 * @file CodePasswordDialog.h
 * @brief A change to the Apoptosis Code that takes the password: a new generated code, or removing an extra sign-in.
 * @author SashexSRB
 *
 * Opened from User Settings › Privacy. It sends the change itself and stays
 * open until the server has answered: closed when it is done, the error
 * under the field when it is not.
 */

#pragma once

#include "src/ui/base/dialogs/PasswordConfirmDialog.h"

namespace synapsys::network { class SocketManager; }
namespace synapsys::controller { class AuthController; }

/**
 * @class CodePasswordDialog
 * @brief What the change does, a new code where there is one, the password, Cancel and the change's button.
 */
class CodePasswordDialog : public synapsys::ui::PasswordConfirmDialog {
    Q_OBJECT

public:
    /** @brief Which change. */
    enum class Change {
        NewCode,    ///< A new generated code, shown once, replacing the current one.
        RemoveExtra ///< Removing the extra sign-in a used code left.
    };

    /** @brief The pop-up for @p change: the answer comes on @p socketManager, the password goes to @p auth. */
    CodePasswordDialog(Change change, synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth,
                       QWidget* parent = nullptr);

    /** @brief Forgets the code. */
    ~CodePasswordDialog() override;

protected:
    /** @brief Sends the change, and waits for its answer. */
    void submit(const QString& password) override;

private:
    Change change_;
    synapsys::controller::AuthController& auth_;
    QString code_;
};
