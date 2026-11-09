/**
 * @file WatchController.h
 * @brief Watch together in a streaming channel's call: the session, the picker, and keeping this copy in step.
 * @author SashexSRB
 *
 * Only while this device is in a streaming channel's call: it asks how its
 * session stands on joining, and is told every change after. The video is
 * the item of a media channel, opened as any item is, fetched and played
 * here (WatchView); the server says only where it should be. Picking needs
 * Share screen; anyone in the call watches, if they see the channel it is
 * from.
 */

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

class ChatPage;
class WatchPickDialog;
class WatchView;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class MessageController;
    class StreamViewController;
    class UiController;
    class VoiceController;

    /**
     * @class WatchController
     * @brief Drives Watch together for the call this device is in.
     */
    class WatchController : public QObject {
        Q_OBJECT
    public:
        WatchController(ChatPage* page, UiController* uiController, MessageController* messageController,
                        network::SocketManager* socketManager, session::ClientSession* session, VoiceController* voice,
                        StreamViewController* streamView, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        void connectSignals();

    private:
        /** @return The streaming channel whose call this device is in; 0 for none. */
        quint64 callChannel() const;

        /** @brief The call changed: a new one asks how its session stands, none lets go of it. */
        void callChanged();

        /** @brief A session as the server told it. */
        void applyState(const QJsonObject& state);

        /** @brief Where the session shows: in place of the tiles while the call's channel is open. */
        void refreshPlace();

        /** @brief The picker, with the videos of every media channel this account sees. */
        void pick();

        /** @brief A page of a media channel's videos, for the picker. */
        void pickerPage(const QJsonObject& obj);

        QString channelName(quint64 channelId) const;
        void send(quint32 magic, const QJsonObject& request);

        QPointer<ChatPage> page_;
        UiController* uiController_;
        MessageController* messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        VoiceController* voice_;
        StreamViewController* streamView_;
        ui::IUserPrompts* prompts_;

        WatchView* view_ = nullptr;
        quint64 call_ = 0;            ///< The call asked about last.
        QJsonObject state_;           ///< As last told; empty for no session.
        qint64 offsetMs_ = 0;         ///< The server's clock minus this one's, when last told.

        /** @brief A video picked from outside the call: started once this device is in it. */
        struct Pending {
            quint64 channel = 0;
            QString sourceChannelId;
            QString itemId;
            qint64 durationMs = 0;
            qint64 sinceMs = 0;
        };
        Pending pending_;

        /** @brief Sends the start of a session in @p channel's call. */
        void startIn(quint64 channel, const QString& sourceChannelId, const QString& itemId, qint64 durationMs);

        QPointer<WatchPickDialog> picker_;
        QSet<QString> pickerWaiting_; ///< The channels whose videos the picker still waits for.
    };

}
