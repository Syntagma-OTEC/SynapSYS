/**
 * @file RegisterDialog.h
 * @brief Dialog for registering a new account.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QLineEdit>

/**
 * @class RegisterDialog
 * @brief Collects a username, password and invite code for a new account.
 */
class RegisterDialog : public QDialog {
    Q_OBJECT

public:
    /**
     * @brief Builds the dialog.
     * @param parent Parent widget.
     */
    RegisterDialog(QWidget *parent = nullptr);

    /**
     * @brief The username that was entered.
     * @return The text, trimmed.
     */
    QString getUsername() const;

    /**
     * @brief The password that was entered, already hashed.
     * @return Its SHA-256, which is what leaves the device.
     */
    QString getPassword() const;

    /**
     * @brief The invite code that was entered.
     * @return The code, empty if the field was left blank.
     */
    QString getInviteCode() const;

private:
    /** @brief Input for the username. */
    QLineEdit *usernameLineEdit;

    /** @brief Input for the password. */
    QLineEdit *passwordLineEdit;

    /** @brief Input for the invite code, if the server requires one. */
    QLineEdit *inviteCodeLineEdit;

    /** @brief Button that confirms registration. */
    QPushButton *registerButton;
};
