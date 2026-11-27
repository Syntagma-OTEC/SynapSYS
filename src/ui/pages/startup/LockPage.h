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

#include "src/ui/base/panels/GlowStagePage.h"

class QLabel;
class QPushButton;

namespace synapsys::ui { class SecretField; }

/** @brief "Welcome back", whose account on which server, the password, Unlock, and Sign out instead. */
class LockPage : public synapsys::ui::GlowStagePage {
    Q_OBJECT

public:
    static QString pageKey() { return QStringLiteral("appLock"); }

    LockPage(synapsys::ui::Scope scope, const QString& username, const QString& serverName, QWidget* parent = nullptr);

    /** @brief Holds the form still while the password is being checked, or lets it go again. */
    void setBusy(bool busy, const QString& error = QString());

    QWidget* initialFocus() override;

signals:
    /** @brief Unlock: the password typed, already gone from the field. */
    void unlockRequested(const QString& password);

    /** @brief "Sign out instead". */
    void signOutRequested();

protected:
    QWidget* glowCard() const override { return card_; }

private:
    /** @brief Sends what is in the field, if anything, and empties it. */
    void submit();

    QWidget* card_ = nullptr;
    synapsys::ui::SecretField* password_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* unlock_ = nullptr;
    QPushButton* signOut_ = nullptr;
};
