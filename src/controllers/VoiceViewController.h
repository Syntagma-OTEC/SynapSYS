#pragma once

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVector>

#include "src/controllers/sources/ChannelSources.h"

class ChatPage;
class QStandardItemModel;
class QTreeView;
class UsersTreeModel;
struct VoiceFace;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class VoiceController;

    /**
     * @class VoiceViewController
     * @brief Shows calls: a voice channel's rooms, the faces under it in the list, the connected panel,
     *        one's own mute and deafen, and a person's menu.
     *
     * Reads VoiceController and draws; what is asked of it goes back there.
     */
    class VoiceViewController : public QObject {
        Q_OBJECT

    public:
        /** @return @p channelId's name as the list shows it; empty when it is not there. */
        QString channelName(quint64 channelId) const;

        /** @return The name a room goes by: the lobby's, or its own. */
        QString roomName(quint64 channelId, quint64 roomId) const;

        VoiceViewController(VoiceController* voice, ChatPage* page, QTreeView* channelTree, QStandardItemModel* channels,
                            UsersTreeModel* members, session::ClientSession* session, const ChannelSources* sources, QObject* parent = nullptr);

        void connectSignals();

    signals:
        void profileRequested(quint64 userId, const QRect& anchor);
        void messageRequested(const QString& userId, const QString& username);
        void openChannelRequested(const QString& channelId);

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @return Who is in @p channelId's call, as they are shown. */
        QVector<VoiceFace> facesOf(quint64 channelId) const;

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

        /** @return Whether this device may change room @p room of @p channelId: Manage Channels, or its maker for a temporary one. */
        bool mayEdit(quint64 channelId, const struct VoiceRoomInfo& room) const;

        VoiceController* voice_;
        QPointer<ChatPage> page_;
        QPointer<QTreeView> channelTree_;
        QStandardItemModel* channels_;
        UsersTreeModel* members_;
        session::ClientSession* session_;
        const ChannelSources*   sources_;
        QSet<quint64> tall_;  ///< The channels whose rows were last laid out taller, for someone in their call.
        int lastShareLevel_ = 1;  ///< The quality picked last for a room's screen: 0 720p30, 1 1080p30, 2 1080p60.
    };

}
