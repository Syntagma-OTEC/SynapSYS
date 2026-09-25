/**
 * @file RecoveryDialog.h
 * @brief Account recovery dialog, by backup code or by seed phrase.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QTabWidget>
#include <QTextEdit>
#include <QLabel>

/**
 * @class RecoveryDialog
 * @brief Collects what either recovery method needs, on one tab each.
 *
 * The backup-code tab takes an account id, a code and a new password. The
 * seed-phrase tab also takes the username, which salts the key derivation; the
 * keypair is derived locally and SocketManager runs the challenge exchange.
 */
class RecoveryDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the dialog with both tabs.
     * @param parent Parent widget.
     */
    explicit RecoveryDialog(QWidget* parent = nullptr);

    /**
     * @brief The account id entered on whichever tab was active.
     * @return The text, trimmed.
     */
    QString accountId()    const;

    /**
     * @brief The new password entered on whichever tab was active.
     * @return The plaintext, which the caller hashes before sending.
     */
    QString newPassword()  const;

    /**
     * @brief The backup code entered on the first tab.
     * @return The code, trimmed and upper-cased.
     */
    QString backupCode()   const;

    /**
     * @brief The username entered on the seed-phrase tab.
     * @return The text, trimmed.
     */

    /**
     * @brief The seed phrase entered on the second tab.
     * @return Its words, split on whitespace.
     */
    QStringList phrase()   const;

    /**
     * @brief Which recovery method the user chose.
     * @return 0 for the backup-code tab, 1 for the seed-phrase tab.
     */
    int activeTab() const;

signals:
    /**
     * @brief The user confirmed recovery by backup code.
     * @param accountId The account to recover.
     * @param code The plaintext backup code.
     * @param newPasswordHash SHA-256 of the new password.
     */
    void backupCodeRecoveryRequested(
        const QString& accountId,
        const QString& code,
        const QString& newPasswordHash
    );
    /**
     * @brief The user confirmed recovery by seed phrase.
     *
     * The salt comes back from the server with the challenge, so no username
     * is needed here and a rename cannot break the derivation.
     *
     * @param accountId The account to recover.
     * @param phrase The 10-word mnemonic.
     * @param newPassword The new password, plain text.
     */
    void seedPhraseRecoveryRequested(
        const QString& accountId,
        const QStringList& phrase,
        const QString& newPassword
    );

private slots:
    /** @brief Validates the active tab's fields, then emits its signal. */
    void onConfirmClicked();

private:
    /** @brief The two recovery methods, one per tab. */
    QTabWidget* tabs;

    /** @brief Account id input on the backup-code tab. */
    QLineEdit* bcAccountIdInput;

    /** @brief Backup code input. */
    QLineEdit* bcCodeInput;

    /** @brief New password input on the backup-code tab. */
    QLineEdit* bcNewPasswordInput;

    /** @brief New password confirmation on the backup-code tab. */
    QLineEdit* bcConfirmPasswordInput;

    /** @brief Account id input on the seed-phrase tab. */
    QLineEdit* spAccountIdInput;

    /** @brief Username input, which salts the key derivation. */

    /** @brief Seed phrase input. */
    QTextEdit* spPhraseInput;

    /** @brief New password input on the seed-phrase tab. */
    QLineEdit* spNewPasswordInput;

    /** @brief New password confirmation on the seed-phrase tab. */
    QLineEdit* spConfirmPasswordInput;

    /** @brief Button that submits the active tab. */
    QPushButton* confirmButton;

    /** @brief Button that closes the dialog without recovering. */
    QPushButton* cancelButton;
};