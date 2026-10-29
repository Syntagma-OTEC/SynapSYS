#pragma once

#include "StreamPanel.h"

#include <QWidget>

class StreamGrid;

namespace synapsys::voice { class VideoFrames; }

/**
 * @class StreamWindow
 * @brief One person's stream in a window of its own: full screen, or popped out beside the app.
 *
 * The only windows the app opens besides its main one: a stream wants a
 * screen of its own. It paints the same tile as the grid (StreamGrid, one
 * tile), with the same buttons; closing it puts the stream back in its tile.
 * Esc, F11 or a double-click leave full screen.
 */
class StreamWindow : public QWidget {
    Q_OBJECT

public:
    enum class Mode { PopOut, FullScreen };

    /** @param owner The app's window: this one goes with it, and full screen opens on its screen. */
    StreamWindow(Mode mode, quint64 userId, synapsys::voice::VideoFrames* frames, QWidget* owner);

    Mode mode() const { return mode_; }
    quint64 userId() const { return userId_; }
    StreamGrid* grid() const { return grid_; }

    /** @brief The stream as it is now; @p channel for the title. */
    void setStream(const StreamView& view, const QString& channel);

    /** @brief Opens it: full screen on the owner's screen, or beside it. */
    void present();

signals:
    /** @brief It closed: the stream goes back to its tile. */
    void closed(quint64 userId);

protected:
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    Mode mode_;
    quint64 userId_;
    QWidget* owner_;
    StreamGrid* grid_ = nullptr;
};
