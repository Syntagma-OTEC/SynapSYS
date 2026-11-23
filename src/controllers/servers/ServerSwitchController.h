/**
 * @file ServerSwitchController.h
 * @brief Going over to another saved server without the sign-in page: one connection at a time, switched in place.
 *
 * The server left stays until the other one is in, as far as one connection
 * allows: a switch that fails goes back to it, with its saved sign-in, or
 * asks its password. Trust checks are the connection's own and are untouched.
 *
 * @author SashexSRB
 */

#pragma once

#include "src/model/SavedServer.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

#include <functional>

class QWidget;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

class AuthController;
class MessageController;
class ServerListController;
class UiController;

/**
 * @class ServerSwitchController
 * @brief Switches between saved servers: what the server menu, Ctrl+K, Ctrl+1–9 and Ctrl+Tab ask for.
 */
class ServerSwitchController : public QObject {
    Q_OBJECT

public:
    /** @brief What the switch needs from the rest of the app. */
    struct Hooks {
        std::function<void()> leave;              ///< Ends the session for a switch: the chat page stays, drafts are kept.
        std::function<void()> toSignInPage;       ///< Ends it as Disconnect does.
        std::function<QString()> callPlace;       ///< "Lounge › Raid team" while in voice, a call or live; empty otherwise.
        std::function<void()> leaveCall;          ///< Leaves it.
    };

    ServerSwitchController(AuthController* auth, ServerListController* servers, network::SocketManager* socketManager,
                           MessageController* messageController, session::ClientSession* session, UiController* uiController,
                           ui::IUserPrompts* prompts, QWidget* window, QObject* parent = nullptr);

    void setHooks(Hooks hooks) { hooks_ = std::move(hooks); }

    /** @brief Follows sign-ins, failures and the way back. Call once. */
    void connectSignals();

    /** @return The saved servers in their order: Ctrl+1 is the first. */
    QVector<model::SavedServer> servers() const;

    /** @return The server signed in to; empty while signed in to none. */
    QString currentServerId() const;

    /** @return Whether a switch is under way. */
    bool isSwitching() const { return state_ != State::Idle; }

    /** @brief Goes over to a saved server; nothing while a switch is under way or within 2 s of the last. */
    void switchTo(const QString& serverId);

    /** @brief Ctrl+1–9: the @p n th saved server, from 1. */
    void switchToNth(int n);

    /** @brief Ctrl+Tab: the server switched from last. */
    void switchBack();

signals:
    /** @brief A switch started or ended. */
    void switchingChanged(bool switching);

private:
    enum class State { Idle, Asking, Connecting, Returning };

    /** @brief Signs in to @p to: with its saved sign-in when the password is empty, else with these. */
    void begin(const model::SavedServer& to, const QString& username, const QString& password, bool remember);

    /** @brief The sign-in that was tried did not go through: back to the server left. */
    void failed();

    /** @brief Back to the server left: its saved sign-in, or its password. */
    void goHome();

    /** @brief Asks for @p server's password; going on signs in with it. */
    void askPassword(const model::SavedServer& server, bool returning);

    /** @brief Puts @p server in the header and the switch's words in the middle. */
    void showStep(const model::SavedServer& server, const QString& title, const QString& line, bool withBack);
    void finish();

    static QString nameOf(const model::SavedServer& server);

    AuthController* auth_;
    ServerListController* servers_;
    network::SocketManager* socketManager_;
    MessageController* messageController_;
    session::ClientSession* session_;
    UiController* uiController_;
    ui::IUserPrompts* prompts_;
    QPointer<QWidget> window_;
    Hooks hooks_;

    State state_ = State::Idle;
    bool homeward_ = false;         ///< The sign-in under way is the one back to the server left.
    bool quiet_ = false;            ///< A connection the switch itself ends: not a failure of the one tried.
    quint64 attempt_ = 0;           ///< Which sign-in is under way; a failure told for an earlier one is let go.
    model::SavedServer from_;       ///< The server left.
    model::SavedServer to_;         ///< The server gone over to.
    QString previous_;              ///< The server switched from last, for Ctrl+Tab.
    qint64 lastSwitchMs_ = 0;
};

}
