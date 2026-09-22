/**
 * @file DmConversationController.h
 * @brief Owns the DM conversation list and the on-screen conversation view state.
 * @author SashexSRB
 *
 * Responsibility: the DmConversationsModel (sidebar list), switching the
 * message view into/out of a DM conversation, the ephemeral-session divider,
 * loading persisted history, and the composer's enabled/placeholder state for
 * whichever conversation is currently on screen.
 */

#pragma once

#include <QObject>
#include <QString>

#include "src/ui/components/models/DmConversationsModel.h"

namespace synapsys::session { class ClientSession; }

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

namespace synapsys::controller {

class MessageController;
class UiController;

/**
 * @class DmConversationController
 * @brief Owns the DM conversation list and current-conversation view state.
 */
class DmConversationController : public QObject {
    Q_OBJECT
public:
    explicit DmConversationController(
        session::ClientSession* session,
        MessageController*      messageController,
        UiController*           uiController,
        Ui::MainWindow*         ui,
        QObject*                parent = nullptr
    );

    /** @brief Connects to the DM view's list-relevant signals and the roster. Call once. */
    void connectSignals();

    DmConversationsModel* model() const { return model_; }

public slots:
    void switchToDmConversation(const QString& peerUserId);
    void refreshDmComposerState();

    /** @brief Reacts to DmSessionController::conversationUpsertRequested. */
    void onConversationUpsertRequested(const QString& peerUserId, const QString& displayName,
                                        DmConversationsModel::SessionState state, bool ephemeral);
    /** @brief Reacts to DmSessionController::conversationSessionStateChanged. */
    void onConversationSessionStateChanged(const QString& peerUserId, DmConversationsModel::SessionState state);
    /** @brief Reacts to DmSessionController::conversationVerifiedChanged. */
    void onConversationVerifiedChanged(const QString& peerUserId, bool verified);
    /** @brief Reacts to DmSessionController::conversationRemoved. */
    void onConversationRemoved(const QString& peerUserId);
    /** @brief Reacts to DmSessionController::conversationDismissed. */
    void onConversationDismissed(const QString& peerUserId);
    /** @brief Reacts to DmSessionController::dmSessionEstablished. */
    void onDmSessionEstablished(const QString& peerUserId, bool ephemeral);
    /** @brief Reacts to DmMessageController::lastMessagePreviewChanged. */
    void onLastMessagePreviewChanged(const QString& peerUserId, const QString& preview, bool markUnread);
    /** @brief Reacts to DmMessageController::composerRefreshNeeded. */
    void onComposerRefreshNeeded(const QString& peerUserId);

signals:
    /**
     * @brief The conversation that was just removed was the one on screen —
     *        the caller (AppController, until channel selection is its own
     *        controller) should switch to a fallback channel.
     */
    void needsChannelFallback();

private slots:
    void onDeleteHistoryRequested(const QString& peerUserId);
    void onUsersRosterChanged();

private:
    struct PeerPresence {
        bool found = false;
        bool online = false;
        bool mailboxEnabled = true;
    };

    session::ClientSession* session_;
    MessageController*      messageController_;
    UiController*           uiController_;
    Ui::MainWindow*         ui_;

    DmConversationsModel* model_;

    void insertDivider(const QString& text);
    QString usernameForUserId(const QString& userId) const;
    PeerPresence presenceForUserId(const QString& userId) const;
};

} // namespace synapsys::controller