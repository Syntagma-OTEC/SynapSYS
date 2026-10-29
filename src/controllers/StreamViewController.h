#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QObject>
#include <QPointer>

class ChatPage;
class UsersTreeModel;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class VoiceController;

    /**
     * @class StreamViewController
     * @brief Shows a streaming channel: who is live, Watch or Join voice, the tiles, and going live.
     *
     * Reads VoiceController and draws on ChatPage's StreamPanel; asks the
     * engine only for the pictures on screen, each at the size its tile
     * needs (a small tile the small layer, a big one the full one). The
     * channel bar's two buttons are this controller's while a streaming
     * channel is open: Join voice, and Start streaming with its menu.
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

        VoiceController* voice_;
        QPointer<ChatPage> page_;
        UsersTreeModel* members_;
        session::ClientSession* session_;
        int lastLevel_ = 1;  ///< The quality last picked: the camera button uses it, and a switch keeps it.
    };

}
