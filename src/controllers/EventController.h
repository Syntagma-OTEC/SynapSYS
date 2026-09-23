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

#include "MessageController.h"
#include "UiController.h"
#include "src/model/User.h"
#include "src/model/Message.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/components/dialogs/RegistrationSuccessDialog.h"

using synapsys::model::User;
using synapsys::model::Message;
using synapsys::controller::UiController;
using synapsys::controller::MessageController;
using synapsys::network::SocketManager;

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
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
         * @brief Constructs the EventHandler.
         *
         * @param ui            Qt Designer UI pointer for direct widget access.
         * @param uiController  Manages page switching and UI models.
         * @param messageController  Owns channel keys and message model.
         * @param socketManager  Network layer — needed for disconnect on logout/recovery.
         * @param mainWindow    Parent window — used as dialog parent.
         * @param parent        Optional QObject parent.
         */
        explicit EventController(
            Ui::MainWindow* ui,
            UiController* uiController,
            MessageController* messageController,
            SocketManager* socketManager,
            session::ClientSession* session,
            ui::IUserPrompts* prompts,
            QMainWindow* mainWindow,
            QObject* parent = nullptr
        );

        /**
         * @brief Connects all MessageController and SocketManager signals to this handle.
         * Call once after construction.
         */
        void connectSignals();

    public slots:
        void onLoginSuccessful(const User& user);
        void onLoginFailed(const QString& error);
        void onRegisterSuccessful(const User& user, const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic);
        void onRegisterFailed(const QString& error);
        void onUpdateSuccessful(const User& user);
        void onUpdateFailed(const QString& error);
        void onRecoverySuccessful();
        void onRecoveryFailed(const QString& error);
        /** @brief Shows the new codes once. They cannot be read back afterwards. */
        void onBackupCodesRegenerated(const QStringList& backupCodes);
        void onBackupCodeRegenerationFailed(const QString& error);
        void onLogoutReceived(const QString& message);
        void onChatMessageReceived(const Message& msg);
        void onChannelHistoryReceived(const QString& channelId, const QVector<Message>& messages);
        void onUserListUpdated(const QJsonObject& obj);
        /**
         * @brief Picks our own entry out of the roster and applies a role change.
         *
         * Role changes arrive as part of the ordinary user-list broadcast; there
         * is no separate message for them.
         */
        void applyOwnRoleFromUserList(const QJsonObject& obj);

        /**
         * @brief Pushes @p user into every cached copy of our own identity.
         *
         * UiController, the message delegate and the administration menu each
         * hold one. Call this whenever the session user changes - at login, on
         * a profile update, on a role change - so they cannot drift apart.
         */
        void applyIdentityToUi(const model::User& user);
        void onSystemMessageReceived(const QString& message);
        void onServerBroadcastReceived(const QString& message);
        void onChannelMappingsReceived(const QHash<QString, uint64_t>& mappings);
        void onChannelsLoaded(const QJsonArray& channelsArray);
        void onMessageEdited(const QString& messageId, const QString& newContent, const QString& channelId);
        void onMessageDeleted(const QString& messageId, const QString& channelId, bool hard);
        void onOlderMessagesReceived(const QString& channelId, const QVector<Message>& messages, bool hasMore);
        void onServerUnreachable(const QString& message);
        void onUserManagementActionResult(bool success, const QString& action, const QString& userId, const QString& error);
        void onForcedDisconnectReceived(const QString& reasonCode);
        void onReconnecting(int attempt, int maxAttempts, int seconds);
        void onReconnected();
        void onReconnectAbandoned();


    private:
        /**
         * @brief Selects the channel with this id in the tree, if it is there.
         *
         * Sets the tree's current index and nothing else: ChannelController
         * listens on currentChanged, so the channel opens by the same path a
         * click would take.
         *
         * @return false if no such channel is in the tree.
         */
        bool selectChannelById(quint64 channelId);

        /**
         * @brief The channel to re-open once a reconnect has re-sent the tree.
         *
         * Captured when the drop happens, because by the time the new session
         * arrives onLoginSuccessful has already reset the current channel to
         * none. Zero means there is nothing to restore.
         */
        quint64 channelToRestore_ = 0;


        Ui::MainWindow* ui;
        UiController* uiController;
        MessageController* messageController;
        SocketManager* socketManager;
        session::ClientSession* session_ = nullptr;
        ui::IUserPrompts* prompts_ = nullptr;
        QMainWindow* mainWindow;
    };
}