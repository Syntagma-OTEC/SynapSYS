/**
 * @file BackupCodeDialog.h
 * @brief "Use a backup code": one code typed on the link page, to recover the account here.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"

#include <QPointer>

class QLabel;
class QLineEdit;
class QPushButton;

namespace synapsys::controller { class CodeRecoveryController; }
namespace synapsys::ui { class SecretField; }

/** @brief Takes one backup code and starts the recovery with it. */
class BackupCodeDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /** @brief Builds the pop-up. */
    explicit BackupCodeDialog(synapsys::controller::CodeRecoveryController* recovery, QWidget* parent = nullptr);

    /** @brief The code typed goes with the pop-up. */
    ~BackupCodeDialog() override;


    /** @brief For the UI harness: types @p code and shows @p error as a refusal would. */
    void showErrorForTests(const QString& code, const QString& error);

    /** @brief For the UI harness: shows the line (and the password field) of a full list. */
    void showRoomForTests(bool password);

private:
    /** @brief Checks the code's shape, then spends it. */
    void submit();

    /** @brief Shows or hides the full list's line and the password field. */
    void showRoom(bool needed, bool password);

    /** @brief Continue, once a code (and the password, when asked for) is typed. */
    void updateContinue();

    /** @brief Greys the pop-up out while the code is checked, or lets it be used again. */
    void setBusy(bool busy) override;

    /** @brief Says why the code did not go through: CodeRecoveryController::error(). */
    void showRefusal(const QString& error);

    QPointer<synapsys::controller::CodeRecoveryController> recovery_;
    QLineEdit* code_ = nullptr;
    QLabel* room_ = nullptr;
    synapsys::ui::SecretField* password_ = nullptr;
    QPushButton* continue_ = nullptr;
};
