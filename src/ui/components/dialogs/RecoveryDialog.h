/**
 * @file RecoveryDialog.h
 * @brief Account recovery dialog with two methods — backup code and seed phrase.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QTabWidget>
#include <QPushButton>
#include <QTextEdit>
#include <QLabel>
#include <QStackedWidget>

/**
 * @class RecoveryDialog
 * @brief Allows users to recover their account using either a backup code
 *        or a 10-word seed phrase.
 *
 * Tab 1 — Backup code: enter account ID + one backup code + new password.
 * Tab 2 — Seed phrase: enter account ID + username + 10-word phrase + new password.
 *          The keypair is derived locally and the server challenge-response
 *          flow is handled externally by SocketManager.
 */
class RecoveryDialog : public QDialog {
    Q_OBJECT
public:
    explicit RecoveryDialog(QWidget* parent = nullptr);

    // Accessors for whichever tab was active on confirm
    QString accountId()    const;
    QString newPassword()  const;

    // Backup code tab
    QString backupCode()   const;

    // Seed phrase tab
    QString username()     const;
    QStringList phrase()   const;

    /** @return 0 = backup code tab, 1 = seed phrase tab */
    int activeTab() const;

signals:
    /**
     * @brief Emitted when the user confirms recovery via backup code.
     * @param accountId  The entered account ID.
     * @param code       The plaintext backup code.
     * @param newPasswordHash SHA-256 hash of the new password.
     */
    void backupCodeRecoveryRequested(
        const QString& accountId,
        const QString& code,
        const QString& newPasswordHash
    );

    /**
     * @brief Emitted when the user confirms recovery via seed phrase.
     *        SocketManager will derive the keypair and start the challenge flow.
     * @param accountId       The entered account ID.
     * @param username        The account username (needed for Argon2 salt).
     * @param phrase          The 10-word mnemonic.
     * @param newPasswordHash SHA-256 hash of the new password.
     */
    void seedPhraseRecoveryRequested(
        const QString& accountId,
        const QString& username,
        const QStringList& phrase,
        const QString& newPasswordHash
    );

private slots:
    void onConfirmClicked();

private:
    QTabWidget* tabs;

    // Backup code tab widgets
    QLineEdit* bcAccountIdInput;
    QLineEdit* bcCodeInput;
    QLineEdit* bcNewPasswordInput;
    QLineEdit* bcConfirmPasswordInput;

    // Seed phrase tab widgets
    QLineEdit* spAccountIdInput;
    QLineEdit* spUsernameInput;
    QTextEdit* spPhraseInput;
    QLineEdit* spNewPasswordInput;
    QLineEdit* spConfirmPasswordInput;

    QPushButton* confirmButton;
    QPushButton* cancelButton;
};