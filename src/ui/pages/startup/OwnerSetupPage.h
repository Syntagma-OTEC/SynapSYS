/**
 * @file OwnerSetupPage.h
 * @brief The owner's first sign-in, after the password: the recovery details, then the Apoptosis Code.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/GlowStagePage.h"

#include <QStringList>

class ApoptosisStep;
class RecoveryStep;

namespace synapsys::network { class SocketManager; }
namespace synapsys::controller { class AuthController; }

/** @brief Owner setup, steps 2 and 3: what recovers the owner's account, then the owner's Apoptosis Code. */
class OwnerSetupPage : public synapsys::ui::GlowStagePage {
    Q_OBJECT

public:
    static QString pageKey() { return QStringLiteral("ownerSetup"); }

    /** @brief How many steps the owner's setup takes: the password, the recovery details, then the code. */
    static constexpr int kSteps = 3;

    OwnerSetupPage(synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, const QString& username, const QString& accountId,
                   const QStringList& backupCodes, const QStringList& mnemonic, QWidget* parent = nullptr);

protected:
    /** @brief Whichever step is up. */
    QWidget* glowCard() const override;
    void fitCards(int room) override;

private:
    RecoveryStep* step_ = nullptr;
    ApoptosisStep* codeStep_ = nullptr;
};
