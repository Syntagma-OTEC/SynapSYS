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

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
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
        Ui::MainWindow*          ui,
        UiController*            uiController,
        MessageController*       messageController,
        network::SocketManager*  socketManager,
        session::ClientSession*  session,
        QObject*                 parent = nullptr
    );

    /** @brief Connects the channel tree, the composer and UiController. Call once. */
    void connectSignals();

public slots:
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

signals:
    /** @brief Ask the composer to cancel any in-progress message edit. */
    void composerResetRequested();

    /** @brief Ask TypingController to clear remote typing indicators. */
    void typingResetRequested();

private:
    /** @brief Qt Designer UI pointer for direct widget access. */
    Ui::MainWindow*          ui_;

    /** @brief Manages page switching and the UI models. */
    UiController*            uiController_;

    /** @brief Parses server frames and emits application events. */
    MessageController*       messageController_;

    /** @brief The connection to the server. */
    network::SocketManager*  socketManager_;

    /** @brief The per-login session state. */
    session::ClientSession*  session_;

    /**
     * @brief Loads and displays the first page of a channel's history.
     * @param channelId The channel to load.
     */
    void loadMessagesForChannel(uint64_t channelId);

    /** @brief Clears the message view and disables the composer. */
    void resetToNoChannelState();
};

} // namespace synapsys::controller