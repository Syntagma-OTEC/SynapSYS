/**
 * @file BackupCodeDialog.h
 * @brief "Use a backup code": one code typed on the link page, to recover the account here (17d-3).
 * @author SashexSRB
 *
 * The pop-up shell of the device pop-ups: title with the cross, what it does,
 * the code field (as the login page's recovery form reads a code), why the
 * last try did not go through, Cancel / Continue. Continue spends the code
 * (CodeRecoveryController::openWithCode()); once the code opened its wrap
 * the pop-up closes and the link page shows the account being restored.
 * A wrong code, codes from before recovery on any device, or too many tries
 * are said in the pop-up, above the buttons.
 *
 * The account's list is fetched as the pop-up opens: when it is full, a line
 * says the device used longest ago makes room, and, without a password
 * sign-in to use, the password field of the removal pop-up follows the code
 * (the rest of that removal takes it).
 */

#pragma once

#include <QDialog>
#include <QPointer>

class QLabel;
class QLineEdit;
class QPushButton;

namespace synapsys::controller { class CodeRecoveryController; }

/**
 * @class BackupCodeDialog
 * @brief Takes one backup code and starts the recovery with it.
 */
class BackupCodeDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the pop-up.
     * @param recovery The recovery it starts.
     * @param parent Parent widget.
     */
    explicit BackupCodeDialog(synapsys::controller::CodeRecoveryController* recovery, QWidget* parent = nullptr);

    /** @brief The code typed goes with the pop-up. */
    ~BackupCodeDialog() override;

    /** @return The board's width: the wrapped lines' own wish for more is not taken. */
    QSize sizeHint() const override { return QSize(minimumWidth(), QDialog::sizeHint().height()); }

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
    void setBusy(bool busy);

    /**
     * @brief Says inline why the code did not go through.
     * @param error CodeRecoveryController::error().
     */
    void showError(const QString& error);

    QPointer<synapsys::controller::CodeRecoveryController> recovery_;
    QLineEdit* code_ = nullptr;
    QLabel* room_ = nullptr;
    QWidget* passwordBox_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* continue_ = nullptr;

    /** @brief A code from this pop-up is being checked. */
    bool busy_ = false;
};
