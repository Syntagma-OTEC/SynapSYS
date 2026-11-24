/**
 * @file LockPage.h
 * @brief The app lock: the whole window, asking for the account's password.
 * @author SashexSRB
 *
 * Shown when the app starts with a remembered sign-in and the lock on, and
 * after the idle time the lock is set to. It covers everything, the server
 * column included, and closes only once the password has opened the vault,
 * or by signing out instead.
 */

#pragma once

#include "src/ui/shell/Page.h"

class QLabel;
class QPushButton;
class QScrollArea;

namespace synapsys::ui { class SecretField; }

/**
 * @class LockPage
 * @brief "Welcome back", whose account on which server, the password, Unlock, and Sign out instead.
 */
class LockPage : public synapsys::ui::Page {
    Q_OBJECT

public:
    static QString pageKey() { return QStringLiteral("appLock"); }

    /**
     * @param scope App for the lock at the start, before any session; Session for the one after idle.
     * @param username The account's name.
     * @param serverName The server it is on.
     */
    LockPage(synapsys::ui::Scope scope, const QString& username, const QString& serverName, QWidget* parent = nullptr);

    /**
     * @brief Holds the form still while the password is being checked, or lets it go again.
     * @param busy Whether a check is running.
     * @param error What went wrong, under the field; empty for nothing.
     */
    void setBusy(bool busy, const QString& error = QString());

    QWidget* initialFocus() override;

signals:
    /**
     * @brief Unlock: the password typed, already gone from the field.
     * @param password The password.
     */
    void unlockRequested(const QString& password);

    /** @brief "Sign out instead". */
    void signOutRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief Sends what is in the field, if anything, and empties it. */
    void submit();

    /** @brief Gives the card the height its wrapped lines need at its width. */
    void refit();

    QScrollArea* scroll_ = nullptr;
    QWidget* card_ = nullptr;
    synapsys::ui::SecretField* password_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* unlock_ = nullptr;
    QPushButton* signOut_ = nullptr;
};
