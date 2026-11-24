/**
 * @file ApoptosisCodePage.h
 * @brief The Apoptosis Code as one more step after signing in, for an account that has none yet.
 * @author SashexSRB
 *
 * An account made before codes existed, or one a recovery left without its
 * code, gets one here once, on the login page's glow: a generated code, or
 * one of its holder's own. Like the recovery details it closes only by
 * Finish, once the server has taken the code.
 */

#pragma once

#include "src/ui/shell/Page.h"

#include <functional>

class ApoptosisStep;
class QScrollArea;

namespace synapsys::network { class SocketManager; }
namespace synapsys::controller { class AuthController; }

/**
 * @brief Sets the account's code once @p step is finished, and holds the step until the server answers.
 *
 * Shared by this page and the owner's setup, the code step's last place.
 *
 * @param step The step.
 * @param socketManager The connection the answer comes on.
 * @param auth Where the password and the code become credentials.
 * @param done Called once the code is set.
 */
void bindApoptosisStep(ApoptosisStep* step, synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, std::function<void()> done);

/**
 * @brief Paints the login page's glow behind a card: the accent, soft behind it, gone well before the edges.
 * @param page The page painted on.
 * @param card The card, in the page's coordinates.
 */
void paintStepGlow(QWidget* page, const QRect& card);

/**
 * @class ApoptosisCodePage
 * @brief "One more step: your Apoptosis Code".
 */
class ApoptosisCodePage : public synapsys::ui::Page {
    Q_OBJECT

public:
    static QString pageKey() { return QStringLiteral("apoptosisCode"); }

    /**
     * @param socketManager The signed-in connection.
     * @param auth Where the code becomes its credential.
     * @param username The account's name, for the rules a chosen code is held to.
     */
    ApoptosisCodePage(synapsys::network::SocketManager& socketManager, synapsys::controller::AuthController& auth, const QString& username, QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    ApoptosisStep* step_ = nullptr;
    QScrollArea* scroll_ = nullptr;
};
