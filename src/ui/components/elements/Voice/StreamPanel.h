#pragma once

#include "VoiceRoomsPanel.h"

#include <QFrame>
#include <QVector>

class QLabel;
class QPushButton;
class QStackedWidget;
class QToolButton;

namespace synapsys::voice { class VideoFrames; }

/** @brief Which of someone's pictures a tile shows while they share a screen and their camera. */
enum class StreamShow : quint8 { Both = 0, Screen = 1, Camera = 2 };

/** @brief Someone live in a streaming channel, as the panel shows them. */
struct StreamView {
    quint64 userId = 0;
    QString name;      ///< What they are shown as.
    QString username;  ///< For their picture and initial.
    QString avatar;    ///< Their picture, base64; empty for their initial.
    QString title;     ///< Their stream's title; may be empty.
    qint64 liveSinceMs = 0;
    bool screen = false;
    bool camera = false;
    bool you = false;
    bool speaking = false;
    int watching = 0;  ///< How many others are in the call.
    bool paused = false;                ///< Not received, for this device only.
    StreamShow show = StreamShow::Both; ///< With a screen and a camera: which to show.
    QString quality;   ///< How it is received, as the focused tile's caption ends: "Auto quality".
    bool sound = false;       ///< Their stream carries sound.
    bool soundMuted = false;  ///< Its sound is muted for this device.
    bool poppedOut = false;   ///< Shown in a window of its own instead.
};

/**
 * @class StreamPanel
 * @brief A streaming channel's streams, above its chat.
 *
 * Outside the call (board VCStreamJoin): who is live, without pictures, and
 * Watch or Join voice; nothing is sent or received before one is picked.
 * Inside (board VCStream): a tile per person live, each painting the newest
 * frame VideoFrames holds for them (a screen with their camera in a corner
 * when they show both), and the round controls under them. Tiles are painted,
 * not widgets: sixteen of them cost one paint per batch of frames.
 *
 * Focus (board VCStreamFocus) makes one tile large with the others in a strip
 * under it. Each tile's ⋯ asks for its menu, which the controller fills; a
 * paused tile offers Resume, one showing a screen and a camera offers Screen,
 * Camera or Both.
 */
class StreamPanel : public QFrame {
    Q_OBJECT

public:
    /** @brief The most tiles; the server allows no more people live. */
    static constexpr int kMaxTiles = 16;

    explicit StreamPanel(QWidget* parent = nullptr);

    /** @brief Where the pictures come from; null for none. */
    void setFrames(synapsys::voice::VideoFrames* frames);

    /**
     * @brief Outside the call: who is live, and whether one may watch or talk.
     * @param canWatch Connect in the channel, and a build with voice.
     * @param canSpeak Speak as well: Join voice is offered.
     */
    void showOutside(const QVector<StreamView>& live, bool canWatch, bool canSpeak);

    /** @brief The state of the round controls in the call. */
    struct Controls {
        bool sharing = false;     ///< This device shows a screen.
        bool camera = false;      ///< This device shows its camera.
        bool canShare = false;
        bool canCamera = false;
        bool inVoice = false;     ///< Talking along; else only watching.
        bool canSpeak = false;
        bool muted = false;
        bool deafened = false;
        bool theatre = false;     ///< The side columns are hidden.
        bool canPopOut = false;   ///< Someone else's stream is there to pop out or show full screen.
    };

    /** @brief Inside the call: a tile per person live, who talks along, and the controls. */
    void showInside(const QVector<StreamView>& tiles, const QVector<VoiceFace>& inVoice, const Controls& controls);

    /** @brief Who is talking changed; nothing else did. */
    void setSpeaking(const QSet<quint64>& userIds);

    /** @brief How the tiles are laid out in the call. */
    enum class Layout { Grid, Focus };

    /** @brief Lays the tiles out as @p layout; in Focus @p focused is the large one (the first if not live). */
    void setLayout(Layout layout, quint64 focused);

    /** @brief One tile as it is on screen now, for asking the right picture size. */
    struct TileSize {
        quint64 userId = 0;
        bool screen = false;  ///< Shows their screen (with a camera corner when they have one).
        bool camera = false;  ///< Shows their camera, alone or in the corner.
        QSize size;
    };

    /** @return The tiles, for what a stream's own window shows the same way. */
    class StreamGrid* grid() const { return grid_; }

    /** @return The round share and camera buttons, what their menus hang from. */
    QWidget* shareButton() const;
    QWidget* cameraButton() const;

    /** @return Every tile shown now, with its size; empty outside the call or while hidden. */
    QVector<TileSize> tileSizes() const;

    /** @brief Whether pop out, theatre and full screen sit beside the round controls (a hub's streaming page has none). */
    void setWindowButtonsShown(bool shown);

    /** @brief Where Watch together plays, in place of the tiles while a session runs; the round controls stay. */
    void setWatchView(QWidget* view);
    void showWatch(bool on);
    bool watchShown() const;

signals:
    void watchRequested();
    void joinVoiceRequested();
    void shareScreenClicked();
    void cameraClicked();
    void microphoneClicked();
    void deafenClicked();
    void leaveClicked();

    /** @brief The tiles changed size or number: the sizes asked for may need to follow. */
    void tilesResized();

    /** @brief A tile was clicked: it is to be focused. */
    void tileClicked(quint64 userId);

    /** @brief A tile's ⋯ was clicked, or the tile right-clicked: its menu, at @p globalPos. */
    void optionsRequested(quint64 userId, const QPoint& globalPos);

    /** @brief Resume on a paused tile. */
    void resumeClicked(quint64 userId);

    /** @brief Screen, Camera or Both was picked on a tile. */
    void showPicked(quint64 userId, StreamShow show);

    /** @brief A tile's sound button: its stream's sound muted or back, for this device. */
    void soundClicked(quint64 userId);

    /** @brief A tile double-clicked: full screen. */
    void tileDoubleClicked(quint64 userId);

    /** @brief Bring back on the tile of a stream in its own window. */
    void bringBackClicked(quint64 userId);

    // The buttons right of the round controls (board VCStream).
    void popOutClicked();
    void theatreClicked();
    void fullScreenClicked();
    void settingsClicked();

private:
    void refreshControls();

    QStackedWidget* pages_ = nullptr;
    class LiveCards* cards_ = nullptr;
    QPushButton* watch_ = nullptr;
    QPushButton* joinVoice_ = nullptr;
    QLabel* explain_ = nullptr;
    class StreamGrid* grid_ = nullptr;
    QStackedWidget* middle_ = nullptr;   ///< The tiles, or Watch together.
    class VoiceStack* voiceStack_ = nullptr;
    QToolButton* share_ = nullptr;
    QToolButton* camera_ = nullptr;
    QToolButton* mic_ = nullptr;
    QToolButton* deafen_ = nullptr;
    QToolButton* leave_ = nullptr;
    QToolButton* theatre_ = nullptr;
    QToolButton* popOut_ = nullptr;
    QToolButton* fullScreen_ = nullptr;
    Controls controls_;
};
