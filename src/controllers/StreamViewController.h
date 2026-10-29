#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVector>

class ChatPage;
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

        /** @brief The People tab: who is live, who talks along, who only watches. */
        void refreshSide(const QVector<CallMember>& members, quint64 me);

        /** @brief How a picture is received: Auto follows the tile, the others are fixed. */
        enum class Quality { Auto = 0, Full = 1, Low = 2 };

        /** @return The words for @p quality, as the menu and the focused tile's caption say it; @p brief as its hint. */
        static QString qualityName(Quality quality, bool brief = false);

        VoiceController* voice_;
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
    };

}
