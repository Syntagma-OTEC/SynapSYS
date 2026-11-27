/**
 * @file RegisterForm.h
 * @brief The login page's form for creating an account.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

class PasswordChecklist;
class QLabel;
class QLineEdit;
class QPushButton;

/** @brief Collects a username, password and invite code for a new account. */
class RegisterForm : public QWidget {
    Q_OBJECT
public:
    /** @brief Builds the form. */
    explicit RegisterForm(QWidget* parent = nullptr);

    /** @brief Says which server the account would be on. @p serverName: Its name; empty when none is chosen. */
    void setServerName(const QString& serverName);

    /** @brief Empties every field, undo history included, as once the account is made or the form is left. */
    void clear();

    /** @brief Puts the focus in the first field. */
    void focusFirst();

    /** @return The password's rules, ticked off as it is typed; the login page shows them beside the form. */
    PasswordChecklist* checklist() const { return checklist_; }

signals:
    /** @brief The form was filled in and sent. */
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
    QLabel* confirmLabel_ = nullptr;
    QLabel* inviteLabel_ = nullptr;
    QLineEdit* username_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLineEdit* confirm_ = nullptr;
    QLineEdit* invite_ = nullptr;
    PasswordChecklist* checklist_ = nullptr;

    /** @brief Lets the form be sent once every field is filled and the password meets its rules. */
    void updateSubmit();
    QPushButton* submit_ = nullptr;
    QPushButton* back_ = nullptr;
};
