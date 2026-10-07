/**
 * @file LoadingController.h
 * @brief Says the chat is on its way while it is: after a login, while a channel loads, while reconnecting.
 * @author SashexSRB
 *
 * A login is answered first and filled in after: the channel tree and the
 * member list follow the answer, and a channel's messages follow the click
 * that opened it. Until they are in, the chat shows a spinner over what
 * they will fill, rather than empty panels that look finished. A lost
 * connection is said too, over the whole chat, with the way out.
 */

#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

class BusyOverlay;
class QTimer;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class MessageController;
    class UiController;

    /**
     * @class LoadingController
     * @brief Shows and hides the chat page's loading overlays from what the session is waiting for.
     */
    class LoadingController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the overlays over the chat page and wires them.
         * @param uiController Owns the chat page.
         * @param messageController Says what has arrived.
         * @param socketManager Says when the connection is lost and back.
         * @param session Says which channel is open.
         * @param parent Qt parent object.
         */
        LoadingController(UiController* uiController, MessageController* messageController,
                          network::SocketManager* socketManager, session::ClientSession* session,
                          QObject* parent = nullptr);

    signals:
        /** @brief The user gave up waiting for a reconnect. */
        void disconnectRequested();

    private:
        /** @brief Hides the chat overlay once the tree and the member list are both in. */
        void finishSessionIfLoaded();

        /** @brief Hides everything: the login is over. */
        void stopAll();

        MessageController*        messageController_;
        network::SocketManager*   socketManager_;
        session::ClientSession*   session_;

        /**
         * @brief Over the whole chat page. Both are held weakly: they are the page's children, and go
         *        with it when the window closes, before the session's last signals reach this.
         */
        QPointer<BusyOverlay> sessionOverlay_;

        /** @brief Over the message list alone. */
        QPointer<BusyOverlay> history_;

        /** @brief Whether the login being loaded has had its channel tree, and its member list. */
        bool channelsIn_ = true;
        bool membersIn_  = true;

        /** @brief The channel whose messages are awaited; 0 for none. */
        quint64 awaitedChannel_ = 0;

        /** @brief Gives up on either wait, so a lost answer never leaves the chat covered. */
        QTimer* sessionTimeout_ = nullptr;
        QTimer* historyTimeout_ = nullptr;
    };

}
