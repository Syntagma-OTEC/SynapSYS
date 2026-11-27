/**
 * @file ApoptosisCodePage.h
 * @brief The Apoptosis Code as one more step after signing in, for an account that has none yet.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/GlowStagePage.h"

#include <functional>

class ApoptosisStep;

namespace synapsys::network { class SocketManager; }
namespace synapsys::controller { class AuthController; }

/** @brief Sets the account's code once @p step is finished, and holds the step until the server answers. */
void bindApoptosisStep(ApoptosisStep* step, synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, std::function<void()> done);

/** @brief "One more step: your Apoptosis Code". */
class ApoptosisCodePage : public synapsys::ui::GlowStagePage {
    Q_OBJECT

public:
    static QString pageKey() { return QStringLiteral("apoptosisCode"); }

    ApoptosisCodePage(synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, const QString& username, QWidget* parent = nullptr);

protected:
    QWidget* glowCard() const override;
    void fitCards(int room) override;

private:
    ApoptosisStep* step_ = nullptr;
};
