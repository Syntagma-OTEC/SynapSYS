/**
 * @file OwnerSetupPage.h
 * @brief The owner's first sign-in, after the password: the recovery details, then the Apoptosis Code.
 * @author SashexSRB
 *
 * The same card a new account gets in the login page, on the same glow, for
 * the owner, whose setup goes on after signing in. Like the login page's step
 * it cannot be closed by Esc or a click, only by Next once everything is
 * saved, and it outlasts the login, so a dropped connection cannot take the
 * codes away.
 */

#pragma once

#include "src/ui/shell/Page.h"

#include <QStringList>

class ApoptosisStep;
class QScrollArea;
class RecoveryStep;

namespace synapsys::network { class SocketManager; }
namespace synapsys::controller { class AuthController; }

/**
 * @class OwnerSetupPage
 * @brief Owner setup, steps 2 and 3: what recovers the owner's account, then the owner's Apoptosis Code.
 */
class OwnerSetupPage : public synapsys::ui::Page {
    Q_OBJECT

public:
    static QString pageKey() { return QStringLiteral("ownerSetup"); }

    /** @brief How many steps the owner's setup takes: the password, the recovery details, then the code. */
    static constexpr int kSteps = 3;

    /**
     * @param socketManager The owner's connection, which the code's answer comes on.
     * @param auth Where the code becomes its credential.
     * @param username The owner's name, for the rules a chosen code is held to.
     */
    OwnerSetupPage(synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, const QString& username, const QString& accountId,
                   const QStringList& backupCodes, const QStringList& mnemonic, QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    RecoveryStep* step_ = nullptr;
    ApoptosisStep* codeStep_ = nullptr;
    QScrollArea* scroll_ = nullptr;
};
