/**
 * @file RegisterForm.h
 * @brief The login page's form for creating an account.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;

/**
 * @class RegisterForm
 * @brief Collects a username, password and invite code for a new account.
 *
 * Stays as it is after it is sent: a refusal leaves what was typed there to
 * be corrected. Leaving the form, or an account made, clears it.
 */
class RegisterForm : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the form.
     * @param parent Parent widget.
     */
    explicit RegisterForm(QWidget* parent = nullptr);

    /**
     * @brief Says which server the account would be on.
     * @param serverName Its name; empty when none is chosen.
     */
    void setServerName(const QString& serverName);

    /** @brief Empties every field, undo history included, as once the account is made or the form is left. */
    void clear();

    /** @brief Puts the focus in the first field. */
    void focusFirst();

signals:
    /**
     * @brief The form was filled in and sent.
     * @param username The username, as typed.
     * @param password The password, plain text; the caller derives what is sent from it.
     * @param inviteCode The invite code.
     */
    void submitted(const QString& username, const QString& password, const QString& inviteCode);

    /** @brief The user went back to signing in. */
    void cancelled();

protected:
    /** @brief Re-reads every string after a language switch. */
    void changeEvent(QEvent* event) override;

private:
    /** @brief Checks the fields, then emits submitted(). */
    void submit();

    /** @brief Sets every string. */
    void retranslate();

    QString serverName_;
    QLabel* heading_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QLabel* usernameLabel_ = nullptr;
    QLabel* passwordLabel_ = nullptr;
    QLabel* inviteLabel_ = nullptr;
    QLineEdit* username_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLineEdit* invite_ = nullptr;
    QPushButton* submit_ = nullptr;
    QPushButton* back_ = nullptr;
};
