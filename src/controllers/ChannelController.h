/**
 * @file ChannelController.h
 * @brief Owns channel selection, history loading/pagination, and channel-scoped
 *        message send/edit/delete over the wire (including bulk ops).
 * @author SashexSRB
 *
 * Extracted from AppController's channel cluster (stage 4). Composer dispatch
 * (sendMessage/confirmAndDeleteMessage/beginMessageEdit/cancelMessageEdit)
 * deliberately stays in AppController, since those must branch between this
 * controller and DmMessageController — that branching is composition-root
 * behaviour, same as the existing switchToDmConversation wrapper.
 *
 * composerResetRequested/typingResetRequested bridge to state this controller
 * doesn't own (AppController's edit state, TypingController's remote-typing
 * state) — everything else (widget manipulation) is done directly, matching
 * the convention already used by the DM cluster controllers.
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
    explicit ChannelController(
        Ui::MainWindow*          ui,
        UiController*            uiController,
        MessageController*       messageController,
        network::SocketManager*  socketManager,
        session::ClientSession*  session,
        QObject*                 parent = nullptr
    );

    /** @brief Connects to the channel tree's/composer's/UiController's channel-relevant signals. Call once. */
    void connectSignals();

public slots:
    void onChannelSelected(const QModelIndex& current, const QModelIndex& previous);
    void handleChannelsUpdate(const QByteArray& payload);
    void requestMoreMessages();
    void handleBulkDeleteMessages(const QStringList& messageIds);
    void handleBulkMoveMessages(const QStringList& messageIds, const QString& targetChannelId);

    /** @brief Selects the first real channel found, or leaves the view cleared if there are none. */
    void switchToFirstAvailableChannel();

    void sendMessageEdit(const QString& messageId, const QString& channelId, const QString& newContent);
    void sendMessageDelete(const QString& messageId, const QString& channelId);

signals:
    /** @brief Ask AppController to cancel any in-progress message edit. */
    void composerResetRequested();
    /** @brief Ask TypingController to clear remote typing indicators. */
    void typingResetRequested();

private:
    Ui::MainWindow*          ui_;
    UiController*            uiController_;
    MessageController*       messageController_;
    network::SocketManager*  socketManager_;
    session::ClientSession*  session_;

    void loadMessagesForChannel(uint64_t channelId);
    void resetToNoChannelState();
};

} // namespace synapsys::controller