/**
 * @file AppController.h
 * @brief Handles all user-initiated actions and owns client session state.
 * @author SashexSRB
 *
 * AppController is the single point of responsibility for reacting to user
 * input and translating it into server requests or UI transitions. As of the
 * DM-cluster split, it is also the composition root for the four DM
 * controllers (DmIdentityController, DmSessionController, DmMessageController,
 * DmConversationController): it constructs them, wires their signals to one
 * another, and still owns the pieces (auth, server list, channels, typing)
 * that haven't been split out yet.
 */

#pragma once

#include <QObject>
#include <QMainWindow>
#include <QModelIndex>

#include "src/model/User.h"
#include "src/model/Message.h"
#include "UiController.h"
#include "MessageController.h"
#include "src/network/SocketManager.h"
#include "src/network/ServerManager.h"
#include "src/ui/components/dialogs/EditProfileDialog.h"
#include "src/ui/components/dialogs/AddServerDialog.h"
#include "src/ui/components/models/ServerListModel.h"
#include "src/i18n/TranslationManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/controllers/dm/DmIdentityController.h"
#include "src/controllers/dm/DmSessionController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/DmConversationController.h"
#include <QTimer>
#include <QMap>
#include <QSettings>

using synapsys::ui::ServerListModel;

using synapsys::model::User;
using synapsys::model::Message;
using synapsys::controller::UiController;
using synapsys::controller::MessageController;
using synapsys::network::SocketManager;
using synapsys::network::ServerManager;

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

namespace synapsys::controller {

class AppController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Constructs the AppController.
     *
     * @param ui              Qt Designer UI — for reading input fields.
     * @param uiController    Manages page switching and UI models.
     * @param translationManager Manages i18n
     * @param messageController Owns channel keys and current channel ID.
     * @param socketManager   Network layer.
     * @param session         Per-login session state, shared with every controller.
     * @param prompts         Blocking-dialog abstraction, shared with every controller.
     * @param mainWindow      Parent window for dialogs.
     * @param parent          Optional QObject parent.
     */
    explicit AppController(
        Ui::MainWindow*    ui,
        UiController*      uiController,
        i18n::TranslationManager* translationManager,
        MessageController* messageController,
        SocketManager*     socketManager,
        session::ClientSession* session,
        ui::IUserPrompts*  prompts,
        QMainWindow*       mainWindow,
        QObject*           parent = nullptr
    );

    void connectSignals();

public slots:
    void handleLogin();
    void handleRegister(const QString& username, const QString& password, const QString& inviteCode);
    void openRegisterDialog();
    void sendMessage();
    void disconnectFromServer();
    void openRecoveryDialog();
    void onChannelSelected(const QModelIndex& current, const QModelIndex& previous);
    void onChangeProfileTriggered();
    void handleChannelsUpdate(const QByteArray& payload);
    void sendMessageEdit(const QString& messageId, const QString& channelId, const QString& newContent);
    void sendMessageDelete(const QString& messageId, const QString& channelId);
    void requestMoreMessages();
    void beginMessageEdit(const QModelIndex& index);
    void cancelMessageEdit();
    void sendUserManagementAction(const QString& action, const QString& userId);
    void onServerContextMenuRequested(const QPoint& pos);
    void onInputTextChanged();
    void onTypingStatusChanged(const QString& channelId, const QString& username, bool isTyping);
    void confirmAndDeleteMessage(const QModelIndex& index);
    void onServerSelectionChanged(const QModelIndex& current, const QModelIndex& previous);
    void confirmRememberedLogin();

    /**
     * @brief Switches the message view into a DM conversation.
     *
     * Thin wrapper: message-edit and typing-indicator state don't belong to
     * DmConversationController, so this resets both here before delegating.
     * Once channel/typing state has its own controller (stage 4/5), this
     * wrapper goes away and callers connect to DmConversationController
     * directly.
     */
    void switchToDmConversation(const QString& peerUserId);

    void handleBulkDeleteMessages(const QStringList& messageIds);
    void handleBulkMoveMessages(const QStringList& messageIds, const QString& targetChannelId);

private:
    Ui::MainWindow*    ui;
    UiController*      uiController;
    i18n::TranslationManager* translationManager = nullptr;
    MessageController* messageController;
    SocketManager*     socketManager;
    session::ClientSession* session_ = nullptr;
    ui::IUserPrompts*  prompts_ = nullptr;
    QMainWindow*       mainWindow;
    ServerManager      serverManager;

    /** @brief Profile editor dialog — owned here, not in MainWindow. */
    EditProfileDialog* editProfileDialog = nullptr;

    void loadMessagesForChannel(uint64_t channelId);
    void resetToNoChannelState();
    QString editingMessageId_;
    QString editingChannelId_;
    bool    isEditingMessage_ = false;

    void populateServerList();

    // Tracks an in-progress "Add Server" probe so the newServerIdentityDiscovered
    // handler knows whether to persist a new SavedServer entry afterward.
    QString pendingAddServerId_;
    QString pendingAddHost_;
    quint16 pendingAddPort_ = 0;

    ServerListModel* serverListModel = nullptr;
    QString selectedServerId() const;

    QString lastSelectedServerId_;
    static constexpr auto kLastServerSettingsKey = "ui/lastSelectedServer";

    void restoreServerSelection();

    bool amTyping_ = false;
    QTimer* typingIdleTimer_ = nullptr;
    QMap<QString, QTimer*> remoteTypingTimers_; // username -> auto-expire timer

    void updateTypingIndicatorLabel();
    void clearTypingIndicators();

    // --- DM cluster: AppController constructs and wires these four, owns none
    //     of their state directly. See ClientSession for what they share. ---
    DmIdentityController*     dmIdentityController_     = nullptr;
    DmSessionController*      dmSessionController_       = nullptr;
    DmMessageController*      dmMessageController_       = nullptr;
    DmConversationController* dmConversationController_  = nullptr;

    void tryAutoLogin();
    void persistRememberedCredentials(const QString& serverId, const QString& username, const QString& passwordHash);
    void clearRememberedCredentials();

    bool autoLoginAttempted_ = false;
    bool pendingRememberFlag_ = false;
    QString pendingRememberUsername_;
    QString pendingRememberPasswordHash_;
    QString pendingRememberServerId_;

    QString pendingPlaintextPassword_;

    void switchToFirstAvailableChannel();
};

} // namespace synapsys::controller