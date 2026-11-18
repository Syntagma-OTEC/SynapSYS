/**
 * @file ChannelController.h
 * @brief Owns channel selection, history loading and pagination, and
 *        channel-scoped message send, edit and delete, bulk operations included.
 * @author SashexSRB
 *
 * State this controller does not own is reached by signal rather than by
 * pointer: composerResetRequested and typingResetRequested exist for that.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QModelIndex>
#include <QSet>
#include <QVector>

#include "src/controllers/sources/ChannelSources.h"
#include "src/model/Message.h"

class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

class MessageController;
class UiController;

/**
 * @class ChannelController
 * @brief Drives channel selection, history, and channel-scoped message operations.
 */
class ChannelController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Builds the controller.
     * @param ui Qt Designer UI pointer for direct widget access.
     * @param uiController Manages page switching and the UI models.
     * @param messageController Parses server frames and emits application events.
     * @param socketManager The connection to the server.
     * @param session The per-login session state.
     * @param parent Qt parent object.
     */
    explicit ChannelController(
        Ui::ChatPage*          ui,
        UiController*            uiController,
        MessageController*       messageController,
        network::SocketManager*  socketManager,
        session::ClientSession*  session,
        const ChannelSources*    sources,
        QObject*                 parent = nullptr
    );

    /** @brief Connects the channel tree, the composer and UiController. Call once. */
    void connectSignals();

public slots:
    /**
     * @brief Scrolls to a message of the open channel or conversation and highlights it.
     *
     * One that is not loaded is shown with the stretch of history around it,
     * detached from the present until the view is scrolled back down to it.
     *
     * @param messageId The message.
     */
    void jumpToMessage(const QString& messageId);

    /**
     * @brief Opens a channel at one of its messages.
     * @param channelId The channel; the open one is not opened again.
     * @param messageId The message.
     */
    void openMessage(const QString& channelId, const QString& messageId);

    /** @brief Leaves a stretch of the past for the channel's newest messages. */
    void jumpToPresent();

    /**
     * @brief Opens the newly selected channel.
     * @param current The channel tree row now selected.
     * @param previous The row that was selected before.
     */
    void onChannelSelected(const QModelIndex& current, const QModelIndex& previous);

    /**
     * @brief Sends a channel structure change to the server.
     * @param payload The serialised channel update.
     */
    void handleChannelsUpdate(const QByteArray& payload);

    /** @brief Asks for the next page of history in the current channel. */
    void requestMoreMessages();

    /**
     * @brief Deletes several messages at once.
     * @param messageIds The messages to delete.
     */
    void handleBulkDeleteMessages(const QStringList& messageIds);

    /**
     * @brief Moves several messages to another channel.
     * @param messageIds The messages to move.
     * @param targetChannelId The channel to move them to.
     */
    void handleBulkMoveMessages(const QStringList& messageIds, const QString& targetChannelId);

    /** @brief Selects the first real channel found, or leaves the view cleared if there are none. */
    void switchToFirstAvailableChannel();

    /**
     * @brief Sends an edit of one channel message.
     * @param messageId The message to edit.
     * @param channelId The channel it is in.
     * @param newContent The replacement text.
     */
    void sendMessageEdit(const QString& messageId, const QString& channelId, const QString& newContent);

    /**
     * @brief Sends a delete of one channel message.
     * @param messageId The message to delete.
     * @param channelId The channel it is in.
     */
    void sendMessageDelete(const QString& messageId, const QString& channelId);

    /**
     * @brief Scrolls to the message a reply answers, fetching or switching to it if needed.
     *
     * A parent further back than the loaded history is paged in, up to twenty
     * pages; one that was moved to another channel is followed there.
     *
     * @param index The reply whose preview was clicked.
     */
    void jumpToReplyParent(const QModelIndex& index);

public:
    /**
     * @brief Seconds this account still waits before writing in a channel under its slow mode.
     * @return 0 when it may write now: no slow mode, a turn that has come, or Manage Messages or Manage Channels there.
     */
    int slowModeWait(quint64 channelId) const;

    /** @brief Records a message just sent in a channel, which starts its slow-mode countdown. */
    void noteSent(quint64 channelId);

    /**
     * @brief Whether text can be encrypted for a channel.
     * @param channelId The channel.
     * @return true once its key has arrived with the channel tree.
     */
    bool canEncryptFor(const QString& channelId) const;

public slots:

signals:
    /** @brief A message of the open forum was asked for: its post, to open. */
    void forumPostRequested(const QString& postId);

    /** @brief Ask the composer to cancel any in-progress message edit. */
    void composerResetRequested();

    /** @brief Ask TypingController to clear remote typing indicators. */
    void typingResetRequested();

    /**
     * @brief A thread's row was clicked: its channel is open now, and the thread is to open beside it.
     * @param threadId The thread.
     */
    void threadRowActivated(const QString& threadId);

private:
    /** @brief Qt Designer UI pointer for direct widget access. */
    Ui::ChatPage*          ui_;

    /** @brief Manages page switching and the UI models. */
    UiController*            uiController_;

    /** @brief Parses server frames and emits application events. */
    MessageController*       messageController_;

    /** @brief The connection to the server. */
    network::SocketManager*  socketManager_;

    /** @brief The per-login session state. */
    session::ClientSession*  session_;
    const ChannelSources*    sources_;

    /**
     * @brief Loads and displays the first page of a channel's history.
     * @param channelId The channel to load.
     */
    void loadMessagesForChannel(uint64_t channelId);

    /** @brief Clears the message view and disables the composer. */
    void resetToNoChannelState();

    /**
     * @brief Applies what the account may do in the open channel to the composer and the view.
     *
     * Sending, attaching and deleting other people's messages each follow a
     * channel permission the server sent with the tree.
     */
    void applyChannelPermissions();

    /** @brief Asks the server for reply parents that are neither loaded nor already asked for. */
    void requestMissingReplyParents();

    /**
     * @brief Takes in reply parents the server looked up.
     * @param messages The ones that exist, still encrypted.
     * @param missing The ids that do not.
     */
    void onMessagesLookedUp(const QVector<synapsys::model::Message>& messages, const QStringList& missing);

    /**
     * @brief Tries the pending jump again after a page of history arrived.
     * @param hasMore Whether there is older history still to page in.
     */
    void continuePendingJump(bool hasMore);

    /**
     * @brief Whether a page of history is for the channel open now.
     * @param channelId The channel the page belongs to.
     * @return false while a conversation is open instead.
     */
    bool isOpenChannel(const QString& channelId) const;

    /**
     * @brief Scrolls a loaded message into the middle of the view and highlights it.
     * @param row Its row in the message model.
     */
    void scrollToAndFlash(int row);

    /** @brief Asks for the stretch of history around a message of the open channel. */
    void requestAround(const QString& messageId);

    /** @brief Detached: asks for the stretch after the newest message loaded. */
    void requestNewerMessages();

    /** @brief Shows the stretch around a message, detached unless it reaches the present. */
    void onAroundMessages(const QString& channelId, const QString& aroundId,
                          const QVector<synapsys::model::Message>& messages, bool hasOlder, bool hasNewer);

    /** @brief Adds the next stretch, and catches up with the present once there is none after it. */
    void onNewerMessages(const QString& channelId, const QVector<synapsys::model::Message>& messages, bool hasNewer);

    /** @brief The view has the newest messages again: what arrived meanwhile goes under them. */
    void attachToPresent();

    /** @brief Decrypts a page for the view, leaving out what has nothing to show. */
    QList<synapsys::model::Message> forDisplay(const QVector<synapsys::model::Message>& messages) const;

    /** @brief Reply parents already asked for in this channel. */
    QSet<QString> requestedRefs_;

    /** @brief The message a jump is still looking for, empty when none is. */
    QString pendingJumpId_;

    /** @brief The channel that jump is looking in. */
    QString pendingJumpChannelId_;

    /** @brief Pages of history the jump may still load before giving up. */
    int jumpPagesLeft_ = 0;

    /** @brief True while a jump looks for the "new messages" line rather than for pendingJumpId_. */
    bool jumpingToNew_ = false;

    /** @brief True while a page of older history is on its way; one at a time. */
    bool loadingOlder_ = false;

    /** @brief True while a newer stretch is on its way, detached; one at a time. */
    bool loadingNewer_ = false;

    /** @brief True while a lookup of missing parents is queued for the next turn of the event loop. */
    bool lookupScheduled_ = false;

    /** @brief Ends the highlight on a message jumped to. */
    QTimer* flashTimer_ = nullptr;

    /**
     * @brief Shows the open channel's slow mode and lock in the bar, and why the composer is closed.
     *
     * Ticks every second while a countdown, a lock or a time-out is shown.
     */
    void refreshModeration();

    /** @return The channel whose slow mode applies in @p channelId: a thread's channel, else itself. */
    quint64 slowChannelOf(quint64 channelId) const;

    /** @brief When this account's next turn comes in each slow channel, in ms since the epoch. */
    QHash<quint64, qint64> slowReadyAt_;

    /** @brief Ticks refreshModeration() while something it shows counts down. */
    QTimer* moderationTick_ = nullptr;
};

} // namespace synapsys::controller