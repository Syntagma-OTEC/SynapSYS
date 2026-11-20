#pragma once

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVector>

#include "src/controllers/sources/ChannelSources.h"

class ChatPage;
class QTreeView;
struct CallFace;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class CallSource;
    class VoiceController;

    /**
     * @class VoiceViewController
     * @brief Shows calls: a voice channel's rooms (a channel's or a hub channel's, through its CallSource), the faces
     *        under it in the list, the connected panel, one's own mute and deafen, and a person's menu.
     */
    class VoiceViewController : public QObject {
        Q_OBJECT

    public:
        /** @return The name a room of @p place's call goes by: the lobby's, or its own. */
        QString roomName(const model::Place& place, quint64 roomId) const;

        VoiceViewController(VoiceController* voice, ChatPage* page, QTreeView* channelTree, session::ClientSession* session,
                            const ChannelSources* sources, QObject* parent = nullptr);

        void connectSignals();

    signals:
        void profileRequested(quint64 userId, const QRect& anchor);
        void messageRequested(const QString& userId, const QString& username);
        /** @brief The call panel was clicked: the place of this device's call is to be opened. */
        void openPlaceRequested(const synapsys::model::Place& place);

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        void refreshRooms();
        /** @brief The list after calls changed: @p channelId's, or any of them when 0. */
        void refreshList(quint64 channelId = 0);
        void refreshSelf();
        void showPersonMenu(quint64 userId, const QPoint& globalPos);
        void showRoomMenu(quint64 roomId, const QPoint& globalPos);

        /** @brief The room form: for room @p roomId, or a new one when 0. */
        void editRoom(quint64 roomId);

        /** @brief The picker for a screen shared with one's voice room (board VSPicker). */
        void openRoomShare();

        /** @return Who in one's voice room watches one's shared screen. */
        int watchersOfMe() const;

        /** @return Whether this device may change room @p room of @p place: Manage Channels, or its maker for a temporary one. */
        bool mayEdit(const model::Place& place, const struct VoiceRoomInfo& room) const;

        VoiceController* voice_;
        QPointer<ChatPage> page_;
        QPointer<QTreeView> channelTree_;
        session::ClientSession* session_;
        const ChannelSources*   sources_;
        QSet<quint64> tall_;  ///< The channels whose rows were last laid out taller, for someone in their call.
        int lastShareLevel_ = 1;  ///< The quality picked last for a room's screen: 0 720p30, 1 1080p30, 2 1080p60.
    };

}
