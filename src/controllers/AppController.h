/**
 * @file AppController.h
 * @brief Handles all user-initiated actions and owns client session state.
 * @author SashexSRB
 *
 * AppController is the single point of responsibility for reacting to user
 * input and translating it into server requests or UI transitions.
 * It owns all session state (current user, current channel) and dialog lifecycle.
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
#include "src/network/PrekeyService.h"
#include "src/ui/components/dialogs/EditProfileDialog.h"
#include "src/ui/components/dialogs/AddServerDialog.h"
#include "src/ui/components/models/ServerListModel.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/i18n/TranslationManager.h"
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
using synapsys::network::PrekeyService;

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
     * @param mainWindow      Parent window for dialogs.
     * @param parent          Optional QObject parent.
     */
    explicit AppController(
        Ui::MainWindow*    ui,
        UiController*      uiController,
        i18n::TranslationManager* translationManager,
        MessageController* messageController,
        SocketManager*     socketManager,
        QMainWindow*       mainWindow,
        QObject*           parent = nullptr
    );

    struct PendingIncomingDmRequest {
        QByteArray ephemeralPublicKey;
        qint64 spkKeyId = 0;
        bool hasOpk = false;
        qint64 opkKeyId = 0;
        bool ephemeral = false;
    };

    struct PendingOutgoingDmRequest {
        QByteArray sessionKey;   // already computed via initiateHandshake, held until accept confirms
        bool ephemeral = false;
    };

    struct PeerPresence {
        bool found = false;
        bool online = false;
        bool mailboxEnabled = true;
    };

    QString dmAccountId_;
    QString dmStoragePassword_;   // kept resident for the session, same as the private keys are
    PrekeyService::PrekeyBundle dmPrekeyBundle_;
    QHash<QString, PendingIncomingDmRequest> pendingIncomingDmRequests_;
    QHash<QString, PendingOutgoingDmRequest> pendingOutgoingDmRequests_;

    QString currentDmPeerId_;
    DmConversationsModel* dmConversationsModel = nullptr;

    void connectSignals();

    /**
     * @brief Returns a reference to the current user.
     *        EventHandler needs this to update it on login.
     */
    User& currentUser() { return currentUser_; }

    /**
     * @brief Returns a reference to the current channel ID.
     *        EventHandler needs this for history filtering.
     */
    uint64_t& currentChannelId() { return currentChannelId_; }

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
    void ensureDmIdentity(const QString& accountId, bool isNewAccount = true);
    void ensurePrekeys(const QString& accountId, const QString& password, bool isFirstTimeIdentity);
    void startDmRequest(const QString& targetUserId, bool ephemeral);
    void sendDmMessage(const QString& toUserId, const QString& plaintext);
    void switchToDmConversation(const QString& peerUserId);
    void endDmSession(const QString& peerUserId);
    void onDmDeleteHistoryRequested(const QString& peerUserId);
    void sendDmMessageEdit(const QString& toUserId, const QString& messageId, const QString& newPlaintext);
    void sendDmMessageDelete(const QString& toUserId, const QString& messageId);
    void onDmMessageEditReceived(const QString& fromUserId, const QString& messageId, const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs);
    void onDmMessageDeleteReceived(const QString& fromUserId, const QString& messageId);
    void handleBulkDeleteMessages(const QStringList& messageIds);
    void handleBulkMoveMessages(const QStringList& messageIds, const QString& targetChannelId);

private:
    Ui::MainWindow*    ui;
    UiController*      uiController;
    i18n::TranslationManager* translationManager = nullptr;
    MessageController* messageController;
    SocketManager*     socketManager;
    QMainWindow*       mainWindow;
    ServerManager      serverManager;

    /** @brief Currently authenticated user. */
    User     currentUser_;

    /** @brief Identifier of the currently selected channel. */
    uint64_t currentChannelId_ = 0;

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

    void tryAutoLogin();
    void persistRememberedCredentials(const QString& serverId, const QString& username, const QString& passwordHash);
    void clearRememberedCredentials();

    bool autoLoginAttempted_ = false;
    bool pendingRememberFlag_ = false;
    QString pendingRememberUsername_;
    QString pendingRememberPasswordHash_;
    QString pendingRememberServerId_;

    QString pendingPlaintextPassword_;
    QByteArray dmDhPublicKey_;
    QByteArray dmDhPrivateKey_;
    QByteArray dmSignPublicKey_;
    QByteArray dmSignPrivateKey_;

    QHash<QString, bool> pendingOutgoingRequestEphemeral_;

    QHash<QString, QList<Message>> ephemeralMessageCache_;
    QSet<QString> ephemeralDividerShown_;   // tracks whether we've shown the "started" divider yet, per peer

    void onPrekeyBundleReceived(const QString& userId, const QByteArray& dhPublicKey,
                                 const QByteArray& signPublicKey, const QByteArray& spkPublicKey,
                                 const QByteArray& spkSignature, qint64 spkKeyId,
                                 bool hasOpk, const QByteArray& opkPublicKey, qint64 opkKeyId,
                                 qint64 timestampMs, const QByteArray& serverSignature);
    void onDmRequestReceived(const QString& fromUserId, const QByteArray& ephemeralPublicKey,
                              qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool ephemeral);
    void onDmRequestAccepted(const QString& fromUserId);
    void onDmRequestRejected(const QString& fromUserId);
    void onDmSessionEndedByPeer(const QString& fromUserId);
    void onDmIdentityReceived(const QString& userId, const QByteArray& dhPublicKey,
                               const QByteArray& signPublicKey, qint64 timestampMs,
                               const QByteArray& serverSignature);
    void onPrekeyCountReceived(int count);
    void onDmMessageReceived(const QString& fromUserId, const QByteArray& ciphertext,
                              const QByteArray& nonce, qint64 timestampMs);
    void onDmMessageRejected(const QString& toUserId, const QString& reason);
    void insertDmDivider(const QString& text);
    QString usernameForUserId(const QString& userId);
    void switchToFirstAvailableChannel();
    PeerPresence presenceForUserId(const QString& userId);
    void refreshDmComposerState();
    void onUsersRosterChanged();
};

} // namespace nerv::controller