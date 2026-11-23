/**
 * @file ChannelViewersController.h
 * @brief Keeps the members list to those who can see the open channel.
 * @author SashexSRB
 *
 * Opening a channel, or a thread, asks the server who can see it
 * (MAGIC_CHANNEL_VIEWERS), and the list beside it shows only them. Until the
 * answer is in, the list stays as it was for the channel before, rather than
 * showing everyone for a moment. A conversation, or nothing open, shows
 * everyone, and so does a refusal.
 *
 * Whatever can change who sees the open channel asks again: a new channel
 * tree, a new role list, or a roster in which someone joined or holds other
 * roles; never a change of presence. Those come in bursts, so they ask at
 * most once in kRefreshDelayMs, and never while an answer for the same
 * channel is still to come: then once more after it.
 */

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>

class QTimer;
class UsersTreeView;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

    class MessageController;
    class ThreadController;

    /**
     * @class ChannelViewersController
     * @brief Asks who can see the open channel, and filters the members list by the answer.
     */
    class ChannelViewersController : public QObject {
        Q_OBJECT
    public:
        /** @brief The least time between two requests asked for by changes rather than by opening. */
        static constexpr int kRefreshDelayMs = 500;

        /**
         * @brief Builds the controller.
         * @param ui The chat page's widgets: the members list.
         * @param messageController The server's answers and what it says changed.
         * @param socketManager The connection to the server.
         * @param session What is open.
         * @param threads The thread open beside its channel.
         * @param parent Qt parent object.
         */
        ChannelViewersController(Ui::ChatPage* ui, MessageController* messageController,
                                 network::SocketManager* socketManager, session::ClientSession* session,
                                 ThreadController* threads, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    private:
        /** @return What the list is for: the open thread, else the open channel; 0 for a conversation or nothing. */
        quint64 shownChannel() const;

        /** @brief Asks for what is open now, if it is not what was last asked for. */
        void followOpen();

        /** @brief Asks for what is open now, whatever was asked before; once the answer is in if one is still to come. */
        void ask();

        /** @brief Asks again once the burst of changes it is part of is over. */
        void askLater();

        /**
         * @brief Filters the list by the server's answer, if it is for what is open.
         * @param channelId The channel or thread the answer is for, as asked.
         * @param answer The answer.
         */
        void onAnswer(const QString& channelId, const QJsonObject& answer);

        /** @brief Shows everyone, as for a conversation, and forgets what was asked. */
        void showEveryone();

        /** @return The members list. */
        UsersTreeView* list() const;

        Ui::ChatPage*            ui_;
        MessageController*       messageController_;
        network::SocketManager*  socketManager_;
        session::ClientSession*  session_;
        ThreadController*        threads_;

        /** @brief The channel or thread last asked about; 0 for none. */
        quint64 asked_ = 0;

        /** @brief Channels and threads asked about whose answers are still to come, on this connection. */
        QSet<quint64> inFlight_;

        /** @brief Whether asked_ changed while its answer was still to come, and is to be asked again after it. */
        bool askAgain_ = false;

        /** @brief Holds a change's request back to at most one in kRefreshDelayMs; also waits out a refusal. */
        QTimer* refresh_ = nullptr;
    };

} // namespace synapsys::controller
