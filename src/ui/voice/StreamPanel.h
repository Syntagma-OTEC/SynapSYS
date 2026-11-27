#pragma once

#include "src/controllers/sources/CallFace.h"

#include "CallControlBar.h"
#include "VoiceRoomsPanel.h"

#include <QFrame>
#include <QVector>

namespace synapsys::ui { class EmptyState; }

class QLabel;
class QPushButton;
class QStackedWidget;

namespace synapsys::voice { class VideoFrames; }

/** @brief A streaming channel's streams, above its chat. */
class StreamPanel : public QFrame {
    Q_OBJECT

public:
    /** @brief The most tiles; the server allows no more people live. */
    static constexpr int kMaxTiles = 16;

    explicit StreamPanel(QWidget* parent = nullptr);

    /** @brief Where the pictures come from; null for none. */
    void setFrames(synapsys::voice::VideoFrames* frames);

    /** @brief Outside the call: who is live, or words saying none is. */
    void showOutside(const QVector<CallFace>& live);

    /** @brief Inside the call: a tile per person live, who talks along, and the controls. */
    void showInside(const QVector<CallFace>& tiles, const QVector<CallFace>& inVoice, const CallControlBar::State& controls);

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

    /** @return The round controls and the extras. */
    CallControlBar* controls() const { return bar_; }

    /** @return Every tile shown now, with its size; empty outside the call or while hidden. */
    QVector<TileSize> tileSizes() const;

    /** @brief Where Watch together plays, in place of the tiles while a session runs; the round controls stay. */
    void setWatchView(QWidget* view);
    void showWatch(bool on);
    bool watchShown() const;

signals:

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

private:
    void refreshControls();

    QStackedWidget* pages_ = nullptr;
    class LiveCards* cards_ = nullptr;
    synapsys::ui::EmptyState* noneLive_ = nullptr;
    class StreamGrid* grid_ = nullptr;
    QStackedWidget* middle_ = nullptr;   ///< The tiles, or Watch together.
    class VoiceStack* voiceStack_ = nullptr;
    CallControlBar* bar_ = nullptr;
    CallControlBar::State state_;
};
