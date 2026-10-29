#pragma once

#include "VoiceRoomsPanel.h"

#include <QFrame>
#include <QVector>

class QLabel;
class QPushButton;
class QStackedWidget;
class QToolButton;

namespace synapsys::voice { class VideoFrames; }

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
    };

    /** @brief Inside the call: a tile per person live, who talks along, and the controls. */
    void showInside(const QVector<StreamView>& tiles, const QVector<VoiceFace>& inVoice, const Controls& controls);

    /** @brief Who is talking changed; nothing else did. */
    void setSpeaking(const QSet<quint64>& userIds);

    /** @brief One tile as it is on screen now, for asking the right picture size. */
    struct TileSize {
        quint64 userId = 0;
        bool screen = false;  ///< Shows their screen (with a camera corner when they have one).
        bool camera = false;  ///< Shows their camera, alone or in the corner.
        QSize size;
    };

    /** @return The round share and camera buttons, what their menus hang from. */
    QWidget* shareButton() const;
    QWidget* cameraButton() const;

    /** @return Every tile shown now, with its size; empty outside the call or while hidden. */
    QVector<TileSize> tileSizes() const;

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

private:
    void refreshControls();

    QStackedWidget* pages_ = nullptr;
    class LiveCards* cards_ = nullptr;
    QPushButton* watch_ = nullptr;
    QPushButton* joinVoice_ = nullptr;
    QLabel* explain_ = nullptr;
    class StreamGrid* grid_ = nullptr;
    class VoiceStack* voiceStack_ = nullptr;
    QToolButton* share_ = nullptr;
    QToolButton* camera_ = nullptr;
    QToolButton* mic_ = nullptr;
    QToolButton* deafen_ = nullptr;
    QToolButton* leave_ = nullptr;
    Controls controls_;
};
