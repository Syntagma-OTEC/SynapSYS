#pragma once

#include "src/controllers/sources/ChannelSources.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"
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
struct CallFace;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class CallSource;
    class VoiceController;
    struct CallMember;

    /**
     * @class StreamViewController
     * @brief Shows a streaming channel, a channel's or a hub channel's (through its CallSource): who is live, Watch or Join
     *        voice, the tiles, going live, the bar's buttons, windows and theater; asks the engine only for the pictures on
     *        screen, each at the size its tile needs.
     */
    class StreamViewController : public QObject {
        Q_OBJECT

    public:
        StreamViewController(VoiceController* voice, ChatPage* page, session::ClientSession* session, const ChannelSources* sources,
                             QObject* parent = nullptr);

        void connectSignals();

        /** @brief What the People tab says of those watching together, beside their names: in step, or loading. */
        void setWatchNotes(const QHash<quint64, QString>& notes);

        /** @brief Shows the open place again: its bar was just set (a hub channel's bar is set after it opens). */
        void refresh();

    signals:
        /** @brief The settings button beside the round controls: Voice and video. */
        void voiceSettingsRequested();

        /** @brief Watch together was picked from Start streaming. */
        void watchTogetherRequested();

        /** @brief Pop out or full screen while Watch together shows: its picture, not a stream's. */
        void watchWindowRequested(bool fullScreen);

    private:
        /** @return The People tab's line for someone live: "<title or what they show> · <n> watching". */
        static QString liveDetail(const QString& title, bool you, bool screen, int others);

        /** @return The windows' tiles, each at its size. */
        QVector<StreamPanel::TileSize> windowTiles() const;

        /** @return The open place's call source when it is a streaming channel; nullptr otherwise. */
        CallSource* streamingOpen() const;

        /** @return Whether this device is in the open place's call and connected. */
        bool inThisCall() const;

        /** @brief A tile's sound button, its Screen/Camera/Both pick, its Resume: for this device, then shown again. */
        void toggleSound(quint64 userId);
        void pickShow(quint64 userId, StreamShow show);
        void resume(quint64 userId);

        /** @brief Start streaming's menu, under the bar's button. */
        void showStartMenu();

        /** @brief Takes or gives back the channel bar's buttons as the open channel asks. */
        void placeChanged();

        /** @brief Asks for the pictures the tiles show, at their sizes. */
        void updateWatched();

        /** @brief The Go live dialog, on the screens' tab or the camera's. */
        void openGoLive(bool camera);

        /** @brief While @p kind goes out, its round button's menu: switch to something else, or stop; above @p anchor. */
        void showLiveMenu(voice::VideoKind kind, QWidget* anchor);

        /** @brief Someone's menu, from their tile or their row: volumes, pause, quality, and a moderator's stop. */
        void showStreamMenu(quint64 userId, const QPoint& globalPos);

        /** @return Who is live in @p place's call, as their tiles show them on this device. */
        QVector<CallFace> liveIn(const model::Place& place) const;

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
        void refreshSide(const model::Place& place);

        /** @brief How a picture is received: Auto follows the tile, the others are fixed. */
        enum class Quality { Auto = 0, Full = 1, Low = 2 };

        /** @return The words for @p quality, as the menu and the focused tile's caption say it; @p brief as its hint. */
        static QString qualityName(Quality quality, bool brief = false);

        VoiceController* voice_;
        QHash<quint64, QString> watchNotes_;
        QPointer<ChatPage> page_;
        session::ClientSession* session_;
        const ChannelSources*   sources_;
        int lastLevel_ = 1;  ///< The quality last picked: the camera button uses it, and a switch keeps it.

        // How this device shows the call; forgotten when it leaves.
        bool focus_ = false;              ///< Focus, else Grid.
        quint64 focused_ = 0;             ///< The large tile in Focus.
        QSet<quint64> paused_;            ///< Not received.
        QHash<quint64, Quality> quality_; ///< Fixed by the menu; Auto otherwise.
        model::Place call_;               ///< The call the above belongs to.
        bool theatre_ = false;
        QString callName_;                ///< The call's channel, as its windows' titles name it.
        QHash<quint64, QPointer<StreamWindow>> popped_;  ///< Popped out, by whose stream.
        QPointer<StreamWindow> fullScreen_;
        QShortcut* theatreKey_ = nullptr;     ///< T
        QShortcut* fullScreenKey_ = nullptr;  ///< F11
    };

}
