/**
 * @file EventController.h
 * @brief Handles all incoming server event responses and updates the UI accordingly.
 * @author SashexSRB
 */

#pragma once

#include <QObject>
#include <QMainWindow>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardItem>

#include <functional>

#include "src/controllers/chat/MessageController.h"
#include "UiController.h"
#include "src/model/User.h"
#include "src/model/Message.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"

using synapsys::model::User;
using synapsys::model::Message;
using synapsys::controller::UiController;
using synapsys::controller::MessageController;
using synapsys::network::SocketManager;

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {
    /** @brief Reacts to all server-pushed events and drives UI state transitions. */
    class EventController : public QObject {
        Q_OBJECT
    public:
        /** @brief Builds the controller. */
        explicit EventController(
            Ui::ChatPage* ui,
            UiController* uiController,
            MessageController* messageController,
            SocketManager* socketManager,
            session::ClientSession* session,
            ui::IUserPrompts* prompts,
            QMainWindow* mainWindow,
            QObject* parent = nullptr
        );

        /** @brief Connects MessageController's and SocketManager's signals. Call once. */
        void connectSignals();

        /** @brief Says which device a removal under way is taking off the account (linked devices). */
        void setDeviceRemovalSource(std::function<QString()> source) { removingDevice_ = std::move(source); }

        /** @brief Whether new codes come after a recovery with a backup code: their page says the code is spent. */
        void setSpentCodeSource(std::function<bool()> source) { spentCode_ = std::move(source); }

        /** @brief Where a codes page's own lead line comes from; taken before the two above when it says anything. Asking clears it. */
        void setLeadLineSource(std::function<QString()> source) { leadLine_ = std::move(source); }

    public slots:
        /** @brief Shows the chat interface for a newly logged-in account. */
        void onLoginSuccessful(const User& user);

        /** @brief Reports a rejected login. */
        void onLoginFailed(const QString& error);

        /** @brief Shows the one-time secrets of a newly created account. */
        void onRegisterSuccessful(const User& user, const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic);

        /** @brief Reports a rejected registration. */
        void onRegisterFailed(const QString& error);

        /** @brief Applies an accepted profile update. */
        void onUpdateSuccessful(const User& user);

        /** @brief Reports a rejected profile update. */
        void onUpdateFailed(const QString& error);

        /** @brief Tells the user their account was recovered. */
        void onRecoverySuccessful();

        /** @brief Reports a rejected recovery. */
        void onRecoveryFailed(const QString& error);

        /** @brief Shows the new codes once. They cannot be read back afterwards. */
        void onBackupCodesRegenerated(const QStringList& backupCodes);

        /** @brief Reports a refused regeneration; the old codes still work. */
        void onBackupCodeRegenerationFailed(const QString& error);

        /** @brief Returns to the auth interface after a logout. */
        void onLogoutReceived(const QString& message);

        /** @brief Displays one incoming channel message. */
        void onChatMessageReceived(const Message& msg);

        /** @brief Displays a page of channel history. */
        void onChannelHistoryReceived(const QString& channelId, const QVector<Message>& messages);

        /** @brief Picks our own entry out of the roster and applies a role change. */
        void applyOwnRoleFromRoster();

        /** @brief Stores the role list in the session and the models that colour by it. */
        void onRolesReceived(const QJsonArray& roles);

        /**
         * @brief Pushes an account into every cached copy of our own identity.
         *
         * UiController, the message delegate and the server settings' access
         * each hold one, so all three are written whenever the session user changes.
         *
         * @param user The account as it now stands.
         */
        void applyIdentityToUi(const model::User& user);

        /** @brief Acts on a control string, or shows what the server says as a notice. */
        void onSystemMessageReceived(const QString& message);

        /** @brief Shows a server-wide announcement. */
        void onServerBroadcastReceived(const QString& message);

        /** @brief Hands the server's ids for new channels to the server settings, if open. */
        void onChannelMappingsReceived(const QHash<QString, uint64_t>& mappings);

        /** @brief Builds the channel tree from the server's structure. */
        void onChannelsLoaded(const QJsonArray& channelsArray);

        /** @brief Applies an edit made to a message already on screen. */
        void onMessageEdited(const QString& messageId, const QString& newContent, const QString& channelId);

        /**
         * @brief Applies a deletion to a message already on screen.
         * @param messageId The message that was deleted.
         * @param channelId The channel it was in.
         * @param hard true if it was removed rather than tombstoned.
         */
        void onMessageDeleted(const QString& messageId, const QString& channelId, bool hard);

        /** @brief Prepends an older page of history to the view. */
        void onOlderMessagesReceived(const QString& channelId, const QVector<Message>& messages, bool hasMore);

        /** @brief Reports that the server could not be reached. */
        void onServerUnreachable(const QString& message);

        /** @brief Reports the outcome of a moderation action. */
        void onUserManagementActionResult(bool success, const QString& action, const QString& userId, const QString& error);

        /** @brief Ends the session because the server cut it off. */
        void onForcedDisconnectReceived(const QString& reasonCode);

        /** @brief Remembers which channel to go back to once a retry logs back in. */
        void onReconnecting(int attempt, int maxAttempts, int seconds);

        /** @brief Returns to the auth interface once the retries run out. */
        void onReconnectAbandoned();

        /** @brief Says why, once the server would not take the session back. */
        void onReconnectRefused();


    private:
        /** @brief Selects the channel with this id in the tree, if it is there. @return false if no such channel is in the tree. */
        bool selectChannelById(quint64 channelId);

        /**
         * @brief The channel to re-open once the tree arrives.
         *
         * After a drop, the one that was open, captured when the drop happens
         * because onLoginSuccessful has already reset the current channel by
         * the time the new session arrives. After a login, the one last open
         * on this server; see lastChannelKey().
         */
        quint64 channelToRestore_ = 0;

        /** @brief Where this device remembers the channel last open for the logged-in account. */
        QString lastChannelKey() const;


        /** @brief Qt Designer UI pointer for direct widget access. */
        Ui::ChatPage* ui;

        /** @brief Manages page switching and the UI models. */
        UiController* uiController;

        /** @brief Owns the channel keys and the message model. */
        MessageController* messageController;

        /** @brief The connection to the server. */
        SocketManager* socketManager;

        /** @brief The per-login session state. */
        session::ClientSession* session_ = nullptr;

        /** @brief How the user is asked questions. */
        ui::IUserPrompts* prompts_ = nullptr;

        /** @brief See setDeviceRemovalSource(). */
        std::function<QString()> removingDevice_;

        /** @brief See setSpentCodeSource(). */
        std::function<bool()> spentCode_;

        /** @brief See setLeadLineSource(). */
        std::function<QString()> leadLine_;

        /** @brief Parent window for dialogs. */
        QMainWindow* mainWindow;
    };
}