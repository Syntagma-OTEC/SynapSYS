/**
 * @file InboxController.h
 * @brief The inbox: recent messages that ping this account, asked of the server's search index.
 * @author SashexSRB
 *
 * The Inbox button over the members list opens it in their place. It lists
 * the last 30 days, newest first, 25 at a time, filtered to mentions of the
 * account, of its roles, or @everyone and @here; muted channels are left out
 * unless All is picked, blocked people always. The button counts the pings
 * that arrived since the inbox was last opened, as this device keeps it.
 */

#pragma once

#include "src/model/Thread.h"
#include "src/ui/components/elements/Inbox/InboxPanel.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>

class ChatPage;
class QTimer;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class ChannelController;
    class MessageController;
    class NotificationController;
    class UiController;

    /**
     * @class InboxController
     * @brief Asks for the inbox, fills its panel, counts what is new and jumps to a card's message.
     */
    class InboxController : public QObject {
        Q_OBJECT

    public:
        InboxController(ChatPage* page, UiController* uiController, MessageController* messageController,
                        network::SocketManager* socketManager, session::ClientSession* session,
                        ChannelController* channelController, NotificationController* notifications,
                        QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    signals:
        /** @brief A card in a thread was picked: open the thread at the message. */
        void threadMessageRequested(const synapsys::model::Thread& thread, const QString& messageId);

    public slots:
        /** @brief An author reminded this account of a post: counted on the button, or listed at once while the inbox is open. */
        void onPostReminded();

    private:
        void open();
        void close();

        /** @brief Asks for a page: the first, or the one after @p olderThan. */
        void ask(const QString& olderThan = QString());

        /** @brief Asks how many arrived since the inbox was last opened, once the login has its channels and settings. */
        void askCount();

        void onAnswer(const QJsonObject& answer);
        void activate(int index);
        void markAllRead();

        /** @return The channels muted on this device, a muted category's channels included, as many as may be sent. */
        QJsonArray skipped() const;

        /** @return When the inbox was last opened on this device, by this account; 0 never. */
        qint64 seenMs() const;
        void setSeen(qint64 ms);

        /** @brief Shows a count on the button. */
        void setNewCount(int count);

        ChatPage*                 page_;
        UiController*             uiController_;
        MessageController*        messageController_;
        network::SocketManager*   socketManager_;
        session::ClientSession*   session_;
        ChannelController*        channelController_;
        NotificationController*   notifications_;
        InboxPanel*               panel_;

        QTimer* retry_ = nullptr;
        int  requestId_ = 0;
        int  countRequest_ = 0;    ///< The request asking for the count, while one is out.
        bool appending_ = false;
        bool channelsKnown_ = false;
        bool counted_ = false;     ///< Asked for this login.
        int  newCount_ = 0;
        qint64 freshAfterMs_ = 0;  ///< Cards sent after this are marked new.
        QHash<QString, model::Thread> threads_;
    };

}
