/**
 * @file ForcePasswordChangeDialog.h
 * @brief The password change an account has to make before it can do anything else.
 * @author SashexSRB
 *
 * Shown after login when the server says the account must set its own
 * password, which is the case for the owner account the server creates on
 * its first run. It cannot be dismissed: closing it ends the session.
 */

#pragma once

#include <QDialog>

class QLineEdit;
class QPushButton;
class QLabel;

namespace synapsys::network { class SocketManager; }

/**
 * @class ForcePasswordChangeDialog
 * @brief Asks for the current and a new password, submits, and waits for the server's answer.
 */
class ForcePasswordChangeDialog : public QDialog {
    Q_OBJECT

public:
    /**
     * @param userId The account changing its password.
     * @param socketManager Where the change is sent.
     * @param parent Parent widget.
     */
    ForcePasswordChangeDialog(const QString& userId,
                              synapsys::network::SocketManager& socketManager,
                              QWidget* parent = nullptr);

public slots:
    /** @brief The server accepted the change; the dialog closes. */
    void onUpdateSucceeded();

    /**
     * @brief The server refused the change; the dialog stays open.
     * @param error What the server said, already translated.
     */
    void onUpdateFailed(const QString& error);

signals:
    /**
     * @brief The change was sent, so the vault can be re-wrapped once it is accepted.
     * @param oldSecret The storage secret currently on the vault.
     * @param newSecret The storage secret to wrap under if accepted.
     * @param legacyOldSecret The pre-domain secret, in case the vault still uses it.
     */
    void passwordChangeSubmitted(const QString& oldSecret, const QString& newSecret, const QString& legacyOldSecret);

    /**
     * @brief The server accepted the new password.
     * @param newHash The SHA-256 of the password now in force, for what has to follow.
     */
    void passwordSet(const QString& newHash);

    /** @brief The user closed the dialog instead of setting a password. */
    void abandoned();

protected:
    /**
     * @brief Ignored while a change is pending; otherwise emits abandoned().
     * @param event The close event.
     */
    void closeEvent(QCloseEvent* event) override;

    /** @brief Same as closing: emits abandoned() unless a change is pending. */
    void reject() override;

private slots:
    /** @brief Validates the fields and sends the change. */
    void onSubmit();

private:
    /** @brief The account changing its password. */
    QString userId_;

    /** @brief Where the change goes. */
    synapsys::network::SocketManager& socketManager_;

    /** @brief True between submit and the server's answer. */
    bool pending_ = false;

    /** @brief True once the server accepted. */
    bool done_ = false;

    /** @brief The hash of the password being set, until the server answers. */
    QString pendingNewHash_;

    QLineEdit*   currentPassword_;
    QLineEdit*   newPassword_;
    QLineEdit*   confirmPassword_;
    QLabel*      status_;
    QPushButton* submit_;
};
