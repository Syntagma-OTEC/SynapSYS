/**
* @file TypingController.h
 * @brief Owns own-typing broadcast and remote-typing-indicator display for channels.
 * @author SashexSRB
 *
 * Extracted from AppController's typing cluster (stage 4). Typing indicators
 * are channel-only (see onInputTextChanged) — DM conversations never send or
 * show typing status, matching the original behaviour.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QMap>
#include <QTimer>

namespace synapsys::network {
    class SocketManager;
}

namespace synapsys::session { class ClientSession; }

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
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
        explicit TypingController(
            Ui::MainWindow*          ui,
            MessageController*       messageController,
            network::SocketManager*  socketManager,
            session::ClientSession*  session,
            QObject*                 parent = nullptr
        );

        /** @brief Connects to the composer's/MessageController's typing-relevant signals. Call once. */
        void connectSignals();

        /** @brief Stops own typing broadcast and clears all remote typing indicators. Call on logout/disconnect. */
        void resetAll();

    public slots:
        void onInputTextChanged();
        void onTypingStatusChanged(const QString& channelId, const QString& username, bool isTyping);
        void clearTypingIndicators();

    private:
        Ui::MainWindow*         ui_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;

        bool amTyping_ = false;
        QTimer* typingIdleTimer_ = nullptr;
        QMap<QString, QTimer*> remoteTypingTimers_; // username -> auto-expire timer

        void updateTypingIndicatorLabel();
    };

} // namespace synapsys::controller