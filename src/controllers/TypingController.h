/**
 * @file TypingController.h
 * @brief Broadcasts this user's typing state and shows everyone else's.
 * @author SashexSRB
 *
 * Channel-only: DM conversations never send or show typing status.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QHash>
#include <QMap>
#include <QTimer>

namespace synapsys::network {
    class SocketManager;
}

namespace synapsys::session { class ClientSession; }

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

    class MessageController;

    /**
     * @class TypingController
     * @brief Broadcasts this user's typing state and displays others' typing state, per channel.
     */
    class TypingController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the controller.
         * @param ui Qt Designer UI pointer for direct widget access.
         * @param messageController Parses server frames and emits application events.
         * @param socketManager The connection to the server.
         * @param session The per-login session state.
         * @param parent Qt parent object.
         */
        explicit TypingController(
            Ui::ChatPage*          ui,
            MessageController*       messageController,
            network::SocketManager*  socketManager,
            session::ClientSession*  session,
            QObject*                 parent = nullptr
        );

        /** @brief Connects the composer's and MessageController's typing signals. Call once. */
        void connectSignals();

        /** @brief Stops broadcasting and clears every indicator. Call on logout. */
        void resetAll();

    public slots:
        /** @brief Starts or refreshes the typing broadcast as the user types. */
        void onInputTextChanged();

        /**
         * @brief Shows or hides one other user's typing indicator.
         * @param channelId The channel they are typing in.
         * @param username Who is typing.
         * @param shownName What they are shown as.
         * @param isTyping true when they started, false when they stopped.
         */
        void onTypingStatusChanged(const QString& channelId, const QString& username, const QString& shownName, bool isTyping);

        /** @brief Clears every remote typing indicator. */
        void clearTypingIndicators();

    private:
        /** @brief Qt Designer UI pointer for direct widget access. */
        Ui::ChatPage*         ui_;

        /** @brief Parses server frames and emits application events. */
        MessageController*      messageController_;

        /** @brief The connection to the server. */
        network::SocketManager* socketManager_;

        /** @brief The per-login session state. */
        session::ClientSession* session_;

        /** @brief True while this user's typing state is broadcast as active. */
        bool amTyping_ = false;

        /** @brief The channel the active broadcast is about: the stop goes there, wherever the user is now. */
        QString typingChannel_;

        /** @brief Ends the active broadcast, if any, in the channel it began in. */
        void stopTyping();

        /**
         * @brief Tells the server which channel is shown, if it changed.
         *
         * The server sends typing notices only to sessions that show their
         * channel, and this is the only channel typing is shown for.
         */
        void sayWhatIsShown();

        /** @brief The channel last said to be shown; see sayWhatIsShown(). */
        quint64 saidViewing_ = 0;

        /** @brief Sends the stop broadcast once typing pauses. */
        QTimer* typingIdleTimer_ = nullptr;

        /** @brief Per-username timer that expires a stale remote indicator. */
        QMap<QString, QTimer*> remoteTypingTimers_;

        /** @brief What each username typing is shown as, as last said. */
        QHash<QString, QString> shownNames_;

        /** @brief Rewrites the indicator label from the live timers. */
        void updateTypingIndicatorLabel();
    };

} // namespace synapsys::controller