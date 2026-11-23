/**
 * @file EventController.h
 * @brief Handles all incoming server event responses and updates the UI accordingly.
 * @author SashexSRB
 *
 * EventController is the single point of responsibility for reacting to server events.
 * It connects to MessageController and SocketManager signals, and drives UI state changes
 * through UiController and direct widget access.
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
    /**
     * @class EventController
     * @brief Reacts to all server-pushed events and drives UI state transitions.
     *
     * Owns reference to all UI and controller dependencies needed to respond
     * to server events. MainWindow delegates all on* slots here, keeping
     * itself focused purely on user-initiated actions.
     */
    class EventController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the controller.
         * @param ui Qt Designer UI pointer for direct widget access.
         * @param uiController Manages page switching and the UI models.
         * @param messageController Owns the channel keys and the message model.
         * @param socketManager The connection to the server.
         * @param session The per-login session state.
         * @param prompts How the user is asked questions.
         * @param mainWindow Parent window for dialogs.
         * @param parent Qt parent object.
         */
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

        /**
         * @brief Says which device a removal under way is taking off the account (linked devices, 17d).
         *
         * Its new backup codes say why the old ones stopped working, and a
         * refused code regeneration is shown in the removal's own pop-up,
         * not as a notice.
         *
         * @param source The name to show for the device being removed; empty while none is.
         */
        void setDeviceRemovalSource(std::function<QString()> source) { removingDevice_ = std::move(source); }

        /**
         * @brief Whether new codes come after a recovery with a backup code (17d-3): their page says the code is spent.
         * @param source Asked once per new set; true clears what it says.
         */
        void setSpentCodeSource(std::function<bool()> source) { spentCode_ = std::move(source); }

        /**
         * @brief Where a codes page's own lead line comes from (17d-3: a device that made room, Start over);
         *        taken before the two above when it says anything. Asking clears it.
         */
        void setLeadLineSource(std::function<QString()> source) { leadLine_ = std::move(source); }

    public slots:
        /**
         * @brief Shows the chat interface for a newly logged-in account.
         * @param user The account that logged in.
         */
        void onLoginSuccessful(const User& user);

        /**
         * @brief Reports a rejected login.
         * @param error What the server said.
         */
        void onLoginFailed(const QString& error);

        /**
         * @brief Shows the one-time secrets of a newly created account.
         * @param user The account that was created.
         * @param accountId Its user-facing account id.
         * @param backupCodes The plaintext backup codes, shown once.
         * @param mnemonic The seed phrase, shown once.
         */
        void onRegisterSuccessful(const User& user, const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic);

        /**
         * @brief Reports a rejected registration.
         * @param error What the server said.
         */
        void onRegisterFailed(const QString& error);

        /**
         * @brief Applies an accepted profile update.
         * @param user The account as it now stands.
         */
        void onUpdateSuccessful(const User& user);

        /**
         * @brief Reports a rejected profile update.
         * @param error What the server said.
         */
        void onUpdateFailed(const QString& error);

        /** @brief Tells the user their account was recovered. */
        void onRecoverySuccessful();

        /**
         * @brief Reports a rejected recovery.
         * @param error What the server said.
         */
        void onRecoveryFailed(const QString& error);

        /**
         * @brief Shows the new codes once. They cannot be read back afterwards.
         * @param backupCodes The plaintext codes just issued.
         */
        void onBackupCodesRegenerated(const QStringList& backupCodes);

        /**
         * @brief Reports a refused regeneration; the old codes still work.
         * @param error What the server said.
         */
        void onBackupCodeRegenerationFailed(const QString& error);

        /**
         * @brief Returns to the auth interface after a logout.
         * @param message Why the session ended; not shown.
         */
        void onLogoutReceived(const QString& message);

        /**
         * @brief Displays one incoming channel message.
         * @param msg The message received.
         */
        void onChatMessageReceived(const Message& msg);

        /**
         * @brief Displays a page of channel history.
         * @param channelId The channel it belongs to.
         * @param messages The messages, oldest first.
         */
        void onChannelHistoryReceived(const QString& channelId, const QVector<Message>& messages);

        /**
         * @brief Picks our own entry out of the roster and applies a role change.
         *
         * Role changes arrive inside the ordinary roster broadcast; there is no
         * separate message for them.
         */
        void applyOwnRoleFromRoster();

        /**
         * @brief Stores the role list in the session and the models that colour by it.
         * @param roles Every role, as RoleDef::toJson wrote them.
         */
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

        /**
         * @brief Acts on a control string, or shows what the server says as a notice.
         * @param message "DISCONNECTED", "ERROR " and a reason, or text to show.
         */
        void onSystemMessageReceived(const QString& message);

        /**
         * @brief Shows a server-wide announcement.
         * @param message The text to show.
         */
        void onServerBroadcastReceived(const QString& message);

        /**
         * @brief Hands the server's ids for new channels to the server settings, if open.
         * @param mappings Temporary id to real id.
         */
        void onChannelMappingsReceived(const QHash<QString, uint64_t>& mappings);

        /**
         * @brief Builds the channel tree from the server's structure.
         * @param channelsArray Categories and channels, as sent.
         */
        void onChannelsLoaded(const QJsonArray& channelsArray);

        /**
         * @brief Applies an edit made to a message already on screen.
         * @param messageId The message that changed.
         * @param newContent Its new text.
         * @param channelId The channel it is in.
         */
        void onMessageEdited(const QString& messageId, const QString& newContent, const QString& channelId);

        /**
         * @brief Applies a deletion to a message already on screen.
         * @param messageId The message that was deleted.
         * @param channelId The channel it was in.
         * @param hard true if it was removed rather than tombstoned.
         */
        void onMessageDeleted(const QString& messageId, const QString& channelId, bool hard);

        /**
         * @brief Prepends an older page of history to the view.
         * @param channelId The channel it belongs to.
         * @param messages The messages, oldest first.
         * @param hasMore Whether further pages exist.
         */
        void onOlderMessagesReceived(const QString& channelId, const QVector<Message>& messages, bool hasMore);

        /**
         * @brief Reports that the server could not be reached.
         * @param message What to show the user.
         */
        void onServerUnreachable(const QString& message);

        /**
         * @brief Reports the outcome of a moderation action.
         * @param success Whether the server carried it out.
         * @param action Which action was requested.
         * @param userId Who it was aimed at.
         * @param error What the server said, when it refused.
         */
        void onUserManagementActionResult(bool success, const QString& action, const QString& userId, const QString& error);

        /**
         * @brief Ends the session because the server cut it off.
         * @param reasonCode Why: a kick, a ban, or a deleted account.
         */
        void onForcedDisconnectReceived(const QString& reasonCode);

        /**
         * @brief Remembers which channel to go back to once a retry logs back in.
         * @param attempt Which attempt is about to be made.
         * @param maxAttempts How many will be made in total.
         * @param seconds How long until this one starts.
         */
        void onReconnecting(int attempt, int maxAttempts, int seconds);

        /** @brief Returns to the auth interface once the retries run out. */
        void onReconnectAbandoned();

        /** @brief Says why, once the server would not take the session back. */
        void onReconnectRefused();


    private:
        /**
         * @brief Selects the channel with this id in the tree, if it is there.
         *
         * Sets the current index and nothing else, so the channel opens by the
         * same path a click would take.
         *
         * @param channelId The channel to select.
         * @return false if no such channel is in the tree.
         */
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

        /**
         * @brief Where this device remembers the channel last open for the logged-in account.
         * @return The settings key, by the server's identity and the user id; empty with neither.
         */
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