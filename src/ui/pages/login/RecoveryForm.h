/**
 * @file RecoveryForm.h
 * @brief The login page's form for recovering an account, by backup code or by seed phrase.
 * @author SashexSRB
 *
 * Both methods take the account id and a new password; one adds a backup
 * code, the other the seed phrase, which is checked here before anything is
 * sent. The keypair is derived locally and SocketManager runs the challenge
 * exchange. Like the registration form, it keeps what was typed until the
 * recovery has gone through.
 */

#pragma once

#include <QWidget>

class PasswordChecklist;
class QButtonGroup;
class QLabel;
class QLineEdit;
class QPushButton;
class QTextEdit;

/**
 * @class RecoveryForm
 * @brief Collects what either recovery method needs.
 *
 * Stays as it is after it is sent, for a refusal to be corrected. Leaving the
 * form, or a recovery gone through, clears it.
 */
class RecoveryForm : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the form with the backup code chosen.
     * @param parent Parent widget.
     */
    explicit RecoveryForm(QWidget* parent = nullptr);

    /**
     * @brief Says which server the account is on.
     * @param serverName Its name; empty when none is chosen.
     */
    void setServerName(const QString& serverName);

    /** @brief Empties every field, undo history included, as once the recovery has gone through or the form is left. */
    void clear();

    /** @brief Puts the focus in the first field. */
    void focusFirst();

    /** @return The new password's rules, ticked off as it is typed; the login page shows them beside the form. */
    PasswordChecklist* checklist() const { return checklist_; }

signals:
    /**
     * @brief The user asked to recover by backup code.
     * @param accountId The account to recover.
     * @param code The backup code.
     * @param newPassword The new password, plain text.
     */
    void backupCodeRecoveryRequested(const QString& accountId, const QString& code, const QString& newPassword);

    /**
     * @brief The user asked to recover by seed phrase.
     *
     * The salt comes back from the server with the challenge, so no username
     * is needed here and a rename cannot break the derivation.
     *
     * @param accountId The account to recover.
     * @param phrase The 10-word mnemonic.
     * @param newPassword The new password, plain text.
     */
    void seedPhraseRecoveryRequested(const QString& accountId, const QStringList& phrase, const QString& newPassword);

    /** @brief The user went back to signing in. */
    void cancelled();

protected:
    /** @brief Re-reads every string after a language switch. */
    void changeEvent(QEvent* event) override;

private:
    /** @brief Checks the chosen method's fields, then emits its signal. */
    void submit();

    /**
     * @brief Shows a notice about the fields.
     * @param title Its heading.
     * @param body What it says.
     */
    void warn(const QString& title, const QString& body);

    /** @brief Sets every string. */
    void retranslate();

    QString serverName_;
    QLabel* heading_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QButtonGroup* methods_ = nullptr;
    QPushButton* byCode_ = nullptr;
    QPushButton* byPhrase_ = nullptr;
    QWidget* methodFields_ = nullptr;
    QLabel* accountLabel_ = nullptr;

    /** @brief Under the account id: what is wrong with it, when something is. */
    QLabel* accountError_ = nullptr;
    QLabel* codeLabel_ = nullptr;
    QLabel* phraseLabel_ = nullptr;
    QLabel* newPasswordLabel_ = nullptr;
    QLabel* confirmLabel_ = nullptr;
    QLineEdit* account_ = nullptr;
    QLineEdit* code_ = nullptr;
    QTextEdit* phrase_ = nullptr;
    QLineEdit* newPassword_ = nullptr;
    QLineEdit* confirm_ = nullptr;
    PasswordChecklist* checklist_ = nullptr;
    QPushButton* submit_ = nullptr;
    QPushButton* back_ = nullptr;
};
