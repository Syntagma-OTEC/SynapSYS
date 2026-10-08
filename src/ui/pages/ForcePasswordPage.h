/**
 * @file ForcePasswordPage.h
 * @brief The password change an account has to make before it can do anything else.
 * @author SashexSRB
 *
 * Shown after login when the server says the account must set its own
 * password, which is the case for the owner account the server creates on
 * its first run. It takes the whole window and cannot be closed: the way out
 * without a new password is to disconnect, since the server refuses
 * everything else anyway.
 */

#pragma once

#include "src/ui/pages/Page.h"

class PasswordChecklist;
class QLabel;
class QLineEdit;
class QPushButton;

namespace synapsys::network { class SocketManager; }

/**
 * @class ForcePasswordPage
 * @brief Asks for the current and a new password, submits, and waits for the server's answer.
 */
class ForcePasswordPage : public synapsys::ui::Page {
    Q_OBJECT
public:
    /** @return The key the page is opened under. */
    static QString pageKey() { return QStringLiteral("forcePassword"); }

    /**
     * @brief Builds the page.
     * @param userId The account changing its password.
     * @param socketManager Where the change is sent.
     * @param parent Parent widget.
     */
    ForcePasswordPage(const QString& userId, synapsys::network::SocketManager& socketManager, QWidget* parent = nullptr);

    /**
     * @brief Says whose password it is, so the new one is checked for the name.
     * @param username The account's username.
     */
    void setUsername(const QString& username);

public slots:
    /** @brief The server accepted the change; the page closes. */
    void onUpdateSucceeded();

    /**
     * @brief The server refused the change; the page stays.
     * @param error What the server said, already translated.
     */
    void onUpdateFailed(const QString& error);

signals:
    /**
     * @brief The change was sent, so the vault can be re-wrapped once it is accepted.
     * @param oldSecret The storage secret currently on the vault.
     * @param newSecret The storage secret to wrap under if accepted.
     */
    void passwordChangeSubmitted(const QString& oldSecret, const QString& newSecret);

    /**
     * @brief The server accepted the new password.
     * @param newHash The SHA-256 of the password now in force, for what has to follow.
     */
    void passwordSet(const QString& newHash);

    /** @brief The user chose to disconnect instead of setting a password. */
    void abandoned();

protected:
    /** @brief Re-reads every string after a language switch. */
    void retranslate() override;

private:
    /** @brief Validates the fields and sends the change. */
    void submit();

    /** @brief The account changing its password. */
    QString userId_;

    /** @brief Where the change goes. */
    synapsys::network::SocketManager& socketManager_;

    /** @brief True between submit and the server's answer. */
    bool pending_ = false;

    /** @brief The hash of the password being set, until the server answers. */
    QString pendingNewHash_;

    QLabel*      intro_ = nullptr;
    QLabel*      currentLabel_ = nullptr;
    QLabel*      newLabel_ = nullptr;
    QLabel*      confirmLabel_ = nullptr;
    QLineEdit*   currentPassword_ = nullptr;
    QLineEdit*   newPassword_ = nullptr;
    QLineEdit*   confirmPassword_ = nullptr;
    PasswordChecklist* checklist_ = nullptr;
    QLabel*      status_ = nullptr;
    QPushButton* submit_ = nullptr;
    QPushButton* disconnect_ = nullptr;
};
