#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVector>

class ChatPage;
class QShortcut;
class StreamGrid;
class StreamWindow;
struct StreamView;
class UsersTreeModel;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class VoiceController;
    struct CallMember;

    /**
     * @class StreamViewController
     * @brief Shows a streaming channel: who is live, Watch or Join voice, the tiles, and going live.
     *
     * Reads VoiceController and draws on ChatPage's StreamPanel; asks the
     * engine only for the pictures on screen, each at the size its tile
     * needs (a small tile the small layer, a big one the full one). The
     * channel bar's two buttons are this controller's while a streaming
     * channel is open: Join voice, and Start streaming with its menu; so
     * are its Grid and Focus tabs while in the call.
     *
     * What each tile's menu sets is for this device alone: a paused picture
     * is not received at all, a fixed quality asks for that layer whatever
     * the tile's size. Both last for the call; Screen, Camera or Both is
     * kept on the device (voice::settings::streamShowFor).
     */
    class StreamViewController : public QObject {
        Q_OBJECT

    public:
        StreamViewController(VoiceController* voice, ChatPage* page, UsersTreeModel* members,
                             session::ClientSession* session, QObject* parent = nullptr);

        void connectSignals();

        /** @brief What the People tab says of those watching together, beside their names: in step, or loading. */
        void setWatchNotes(const QHash<quint64, QString>& notes);

    signals:
        /** @brief The settings button beside the round controls: Voice and video. */
        void voiceSettingsRequested();

        /** @brief Watch together was picked from Start streaming. */
        void watchTogetherRequested();

        /** @brief Pop out or full screen while Watch together shows: its picture, not a stream's. */
        void watchWindowRequested(bool fullScreen);

    private:
        /** @return Whether the open channel is a streaming channel. */
        bool streamingOpen() const;

        /** @return Whether this device is in the open channel's call. */
        bool inThisCall() const;

        void refresh();

        /** @brief Takes or gives back the channel bar's buttons as the open channel asks. */
        void placeChanged();

        /** @brief Asks for the pictures the tiles show, at their sizes. */
        void updateWatched();

        /** @brief The Go live dialog, on the screens' tab or the camera's. */
        void openGoLive(bool camera);

        /** @brief The Start streaming menu, under the bar's button. */
        void showStartMenu();

        /** @brief While @p kind goes out, its round button's menu: switch to something else, or stop; above @p anchor. */
        void showLiveMenu(voice::VideoKind kind, QWidget* anchor);

        /** @brief Someone's menu, from their tile or their row: volumes, pause, quality, and a moderator's stop. */
        void showStreamMenu(quint64 userId, const QPoint& globalPos);

        /** @return Who is live in @p channelId's call, as their tiles show them on this device. */
        QVector<StreamView> liveIn(quint64 channelId) const;

        /** @brief The screen shared in one's voice room that this device watches, as the room panel's tile. */
        void refreshRoomShare();

        /** @brief The streams in windows of their own follow the call; one whose stream ended closes. */
        void refreshWindows();

        /** @brief Whose stream sound is received, at what volume: everyone live in the call, but those muted here. */
        void applyStreamSound();

        /** @brief @p userId's stream in a window of its own: full screen, or popped out. */
        void openWindow(bool fullScreen, quint64 userId);
        void closeWindows();

        /** @brief Theatre: the side columns folded away, as long as a streaming channel is open in the call. */
        void setTheatre(bool on);

        /** @brief Pop out or full screen from the bar: the focused stream, the only one, or one picked from a menu. */
        void openFromBar(bool fullScreen, QWidget* anchor);

        /** @brief The menu, the sound and the Screen/Camera/Both buttons of a stream's own window. */
        void connectWindow(StreamWindow* window);

        /** @brief The People tab: who is live, who talks along, who only watches. */
        void refreshSide(const QVector<CallMember>& members, quint64 me);

        /** @brief How a picture is received: Auto follows the tile, the others are fixed. */
        enum class Quality { Auto = 0, Full = 1, Low = 2 };

        /** @return The words for @p quality, as the menu and the focused tile's caption say it; @p brief as its hint. */
        static QString qualityName(Quality quality, bool brief = false);

        VoiceController* voice_;
        QHash<quint64, QString> watchNotes_;
        QPointer<ChatPage> page_;
        UsersTreeModel* members_;
        session::ClientSession* session_;
        int lastLevel_ = 1;  ///< The quality last picked: the camera button uses it, and a switch keeps it.

        // How this device shows the call; forgotten when it leaves.
        bool focus_ = false;              ///< Focus, else Grid.
        quint64 focused_ = 0;             ///< The large tile in Focus.
        QSet<quint64> paused_;            ///< Not received.
        QHash<quint64, Quality> quality_; ///< Fixed by the menu; Auto otherwise.
        quint64 call_ = 0;                ///< The call the above belongs to.
        bool theatre_ = false;
        QString callName_;                ///< The call's channel, as its windows' titles name it.
        QHash<quint64, QPointer<StreamWindow>> popped_;  ///< Popped out, by whose stream.
        QPointer<StreamWindow> fullScreen_;
        QShortcut* theatreKey_ = nullptr;     ///< T
        QShortcut* fullScreenKey_ = nullptr;  ///< F11
    };

}
