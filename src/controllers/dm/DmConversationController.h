/**
 * @file DmConversationController.h
 * @brief Owns the DM conversation list and the on-screen conversation view state.
 * @author SashexSRB
 *
 * Owns the sidebar list model, switching the message view into and out of a
 * DM, the ephemeral-session divider, loading persisted history, and the
 * composer's state for whichever conversation is on screen.
 */

#pragma once

#include <functional>

#include <QObject>
#include <QString>

#include "src/network/DmUnreadStore.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/model/Message.h"
#include <QHash>
#include <QList>
#include <QSet>

class QTimer;

namespace synapsys::session { class ClientSession; }

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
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
    /**
     * @brief Everything a conversation shows, oldest first.
     *
     * What is on disk, its history events included, and what this session
     * holds in memory, in the order it happened: with history switched on
     * and off, an ephemeral stretch sits between stored messages.
     *
     * @param peerUserId The conversation.
     * @param includeHeld Whether what this session holds in memory is included;
     *        without it, only what is saved on disk.
     * @return Its messages and dividers.
     */
    QList<model::Message> timelineFor(const QString& peerUserId, bool includeHeld = true) const;

    /**
     * @brief Builds the controller and its list model.
     * @param session The per-login session state.
     * @param messageController Parses server frames and emits application events.
     * @param uiController Manages page switching and the UI models.
     * @param ui Qt Designer UI pointer for direct widget access.
     * @param parent Qt parent object.
     */
    explicit DmConversationController(
        session::ClientSession* session,
        MessageController*      messageController,
        UiController*           uiController,
        Ui::ChatPage*         ui,
        QObject*                parent = nullptr
    );

    /** @brief Connects the DM view's list signals and the roster. Call once. */
    void connectSignals();

    /**
     * @brief The model backing the conversation list.
     * @return The model, owned by this controller.
     */
    DmConversationsModel* model() const { return model_; }

    /** @brief Whether a request to a linked server's person went and is not answered yet (17g-2b): DmSessionController's. */
    void setRequestOutstanding(std::function<bool(const QString&)> outstanding) { requestOutstanding_ = std::move(outstanding); }

    /** @brief Whether the composer may take files for a conversation (17g-3): ComposerController's rule, set by the app. */
    void setAttachmentsAllowed(std::function<bool(const QString&)> allowed) { attachmentsAllowed_ = std::move(allowed); }

    /** @brief The largest file a conversation takes now, in bytes (ComposerController::fileCapFor()), for the composer's cap line (17g-3b). */
    void setFileCap(std::function<qint64(const QString&)> cap) { fileCap_ = std::move(cap); }

    /**
     * @brief The home server closed a conversation with a linked server's person (17g-3): its row stays while the
     *        app runs, its composer closed, until a new request or session opens it again.
     */
    void markClosed(const QString& peerUserId);

    /** @return Whether markClosed() holds for @p peerUserId. */
    bool isClosed(const QString& peerUserId) const { return closed_.contains(peerUserId); }

    /**
     * @brief How the other person is told of an export; see DmMessageController::sendExportNotice.
     * @param sender Returns false when the notice could not be sent; the file is then removed.
     */
    void setExportNoticeSender(std::function<bool(const QString&)> sender) { exportNoticeSender_ = std::move(sender); }

    using ReadPosition = synapsys::network::DmUnreadStore::Position;

    /** @return Every conversation's last message read (the sync log keeps them in step). */
    QHash<QString, ReadPosition> readPositions();

    /**
     * @brief Another device read up to @p position: what was sent no later than it is read here too.
     * @return Whether it was taken (false: this device read as far already).
     */
    bool applySyncedReadPosition(const QString& peerUserId, const ReadPosition& position);

    /** @brief The history of @p peerUserId changed under the view (sync log): shown again if it is open. */
    void reloadShownHistory(const QString& peerUserId);

public slots:
    /** @brief A message of @p peerUserId came (@p seen: in front of the user); own messages never come here. */
    void onMessageArrived(const QString& peerUserId, const QString& messageId, qint64 timestampMs, bool seen);

    /** @brief Saves the unread counts and forgets them, at logout. */
    void resetUnreadState();

    /**
     * @brief Shows a DM conversation in the message view.
     * @param peerUserId The conversation to open.
     */
    void switchToDmConversation(const QString& peerUserId);

    /** @brief Re-evaluates whether the composer should be enabled. */
    void refreshDmComposerState();

    /**
     * @brief Creates or updates one conversation row.
     * @param peerUserId The conversation's peer.
     * @param displayName The name to show.
     * @param state The session state to show.
     * @param ephemeral Whether the conversation keeps no history.
     */
    void onConversationUpsertRequested(const QString& peerUserId, const QString& displayName,
                                        DmConversationsModel::SessionState state, bool ephemeral);

    /**
     * @brief Updates one conversation's session state.
     * @param peerUserId The conversation's peer.
     * @param state The state to show.
     */
    void onConversationSessionStateChanged(const QString& peerUserId, DmConversationsModel::SessionState state);

    /**
     * @brief Updates one conversation's verified badge.
     * @param peerUserId The conversation's peer.
     * @param verified Whether the safety number was confirmed.
     */
    void onConversationVerifiedChanged(const QString& peerUserId, bool verified);

    /**
     * @brief Removes a conversation, falling back to a channel if it was open.
     * @param peerUserId The conversation to remove.
     */
    void onConversationRemoved(const QString& peerUserId);

    /**
     * @brief Removes a conversation, leaving the view blank if it was open.
     * @param peerUserId The conversation to remove.
     */
    void onConversationDismissed(const QString& peerUserId);

    /**
     * @brief Marks a conversation usable and shows its divider if needed.
     * @param peerUserId The conversation's peer.
     * @param ephemeral Whether the conversation keeps no history.
     */
    void onDmSessionEstablished(const QString& peerUserId, bool ephemeral);

    /**
     * @brief Updates one conversation row's preview line.
     * @param peerUserId The conversation's peer.
     * @param preview The text to show under its name.
     * @param markUnread Whether the row should be marked unread.
     */
    void onLastMessagePreviewChanged(const QString& peerUserId, const QString& preview, bool markUnread);

    /**
     * @brief Re-evaluates the composer for one conversation.
     * @param peerUserId The conversation affected.
     */
    void onComposerRefreshNeeded(const QString& peerUserId);

    /**
     * @brief Shows a conversation's new history mode in the list.
     * @param peerUserId The conversation.
     * @param ephemeral Whether any of it is kept off disk now.
     */
    void onHistoryModeChanged(const QString& peerUserId, bool ephemeral);

    /**
     * @brief Saves a conversation as an HTML file the user chooses, then tells the peer.
     *
     * Only while the other person can be told: saving an ephemeral
     * conversation behind their back is not what they agreed to.
     *
     * @param peerUserId The conversation.
     */
    void onExportRequested(const QString& peerUserId);

signals:
    /**
     * @brief A conversation was saved to a file, and the other person told.
     * @param peerUserId The conversation.
     */
    void conversationExported(const QString& peerUserId);

    /**
     * @brief The removed conversation was the one on screen.
     *
     * The composition root should switch to a fallback channel.
     */
    void needsChannelFallback();

    /** @brief A conversation's last message read moved on. */
    void readPositionChanged(const QString& peerUserId);

private slots:
    /**
     * @brief Confirms, then deletes one conversation's stored history.
     * @param peerUserId The conversation to clear.
     */
    void onDeleteHistoryRequested(const QString& peerUserId);

    /** @brief Refreshes names and presence after a roster update. */
    void onUsersRosterChanged();

private:
    std::function<bool(const QString&)> requestOutstanding_;
    std::function<bool(const QString&)> attachmentsAllowed_;
    std::function<qint64(const QString&)> fileCap_;
    QSet<QString> closed_;   ///< Conversations the home server closed (markClosed()).

    /** @brief Most rows a conversation opens on, to reach back to its new-messages line: its layouts stay cached. */
    static constexpr int kMostShownRows = 3000;

    /** @brief How many older rows one scroll to the top brings in. */
    static constexpr int kOlderPageRows = 500;

    /**
     * @brief Brings in the next stretch of saved messages above the oldest shown, as a channel's older pages come.
     *
     * The conversation opens on its newest rows only; a history of tens of
     * thousands laid out whole made every new message a pass over all of them.
     */
    void showOlderRows();

    /** @brief Drops the oldest rows once the open conversation follows the newest and holds more than a channel would. */
    void trimShownRows();

    /** @brief Connects the composer notice's Unblock, once. */
    void wireBlockNotice();

    bool blockNoticeWired_ = false;

    /** @brief See setExportNoticeSender(). */
    std::function<bool(const QString&)> exportNoticeSender_;

    /**
     * @struct PeerPresence
     * @brief What the roster says about one peer.
     */
    struct PeerPresence {
        bool found = false;         ///< Whether the roster has an entry at all.
        bool online = false;        ///< Whether they are connected.
        bool mailboxEnabled = true; ///< Whether they accept messages while offline.
    };

    /** @brief The per-login session state. */
    session::ClientSession* session_;

    /** @brief Parses server frames and emits application events. */
    MessageController*      messageController_;

    /** @brief Manages page switching and the UI models. */
    UiController*           uiController_;

    /** @brief Qt Designer UI pointer for direct widget access. */
    Ui::ChatPage*         ui_;

    /** @brief Model backing the conversation list, owned here. */
    DmConversationsModel* model_;

    /** @brief Unread count per peer, mirrored from the model so it outlives its rows. */
    QHash<QString, int> unread_;

    /** @brief Whether unread_ has been read from disk for this login. */
    bool unreadLoaded_ = false;

    /** @brief Read positions and the send times of unread messages, saved with the counts. */
    synapsys::network::DmUnreadStore::Extra unreadExtra_;

    /** @brief The newest message the peer sent in each conversation this session (a read position's candidate). */
    QHash<QString, ReadPosition> latest_;

    /** @brief Moves a conversation's read position on (never back). */
    void setReadPosition(const QString& peerUserId, const ReadPosition& position);

    /** @brief Debounces writes of the counts. */
    QTimer* unreadSaveTimer_ = nullptr;

    /** @brief Reads the saved counts once the vault is open, the first time they are needed. */
    void ensureUnreadLoaded();

    /**
     * @brief Copies one conversation's count from the model and schedules a save.
     * @param peerUserId The conversation.
     */
    void syncUnread(const QString& peerUserId);

    /**
     * @brief Adds a row for a stored conversation that has none yet.
     * @param peerUserId The conversation.
     * @return true if a row exists afterwards.
     */
    bool ensureRow(const QString& peerUserId);


    /**
     * @brief The display name for a user id.
     * @param userId The user to name.
     * @return Their username, or the id itself if the roster has no entry.
     */
    QString usernameForUserId(const QString& userId) const;

    /**
     * @brief What a user id is shown as, where only showing is asked.
     * @param userId The user to name.
     * @return Their display name, else as usernameForUserId().
     */
    QString shownNameForUserId(const QString& userId) const;

    /**
     * @brief What the roster says about one peer.
     * @param userId The user to look up.
     * @return Their presence, with found false if there is no entry.
     */
    PeerPresence presenceForUserId(const QString& userId) const;

    /**
     * @brief Copies the roster's picture, presence and status for a peer onto their conversation.
     * @param peerUserId The conversation.
     */
    void refreshPeerProfile(const QString& peerUserId);
};

} // namespace synapsys::controller