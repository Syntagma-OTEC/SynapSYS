/**
* @file RegisterDialog.h
 * @brief Dialog for registering a new user with username, email, and password.
 * @author SashexSRB
 */


#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QFormLayout>

/**
 * @class RegisterDialog
 * @brief Provides a simple registration dialog for entering username, email, and password.
 */
class RegisterDialog : public QDialog {
    Q_OBJECT

public:
    /**
     * @brief Constructs a registration dialog.
     * @param parent Optional parent QWidget.
     */
    RegisterDialog(QWidget *parent = nullptr);

    /**
     * @brief Retrieves the username entered by the user.
     * @return QString containing the username.
     */
    QString getUsername() const;

    /**
     * @brief Retrieves the password entered by the user, hashed for security.
     * @return QString containing the hashed password.
     */
    QString getPassword() const;

    QString getInviteCode() const;

private:
    /** @brief Input for username. */
    QLineEdit *usernameLineEdit;

    /** @brief Input for password. */
    QLineEdit *passwordLineEdit;

    QLineEdit *inviteCodeLineEdit;

    /** @brief Button to confirm registration. */
    QPushButton *registerButton;
};
