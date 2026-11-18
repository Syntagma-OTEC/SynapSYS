#pragma once

#include "StreamPanel.h"

#include <QElapsedTimer>
#include <QRect>
#include <QVector>
#include <QWidget>

class QTimer;

namespace synapsys::voice { class VideoFrames; }

/**
 * @class StreamGrid
 * @brief The painted tiles of a streaming call: as a grid, or one large over a strip (Focus).
 *
 * Each tile paints the newest frame VideoFrames holds for it; buttons on the
 * tiles (⋯, the stream's sound, Resume, Bring back, Screen/Camera/Both) are
 * painted too and only reported by signal. Frames repaint at most every 16 ms
 * and only the tiles whose picture changed. StreamPanel shows one under its
 * controls; a stream in a window of its own (full screen, popped out) shows
 * one with a single tile.
 */
class StreamGrid : public QWidget {
    Q_OBJECT

public:
    explicit StreamGrid(QWidget* parent = nullptr);

    void setFrames(synapsys::voice::VideoFrames* frames);
    void setTiles(const QVector<StreamView>& tiles);
    void setSpeaking(const QSet<quint64>& ids);
    void setLayout(StreamPanel::Layout layout, quint64 focused);

    /** @brief A DM call's tiles (board DMCallVideo): no LIVE, no count of who watches, no hint in the strip. */
    void setCallMode(bool on) { callMode_ = on; update(); }

    /** @brief Where a tile goes, and how it is drawn there. */
    enum class Kind { Grid, Big, Strip };
    struct TileSlot {
        int index = 0;  ///< Into tiles().
        QRect rect;
        Kind kind = Kind::Grid;
    };

    /** @return Each tile's place for the current size; in Focus the large one first. */
    QVector<TileSlot> layoutTiles() const;

    const QVector<StreamView>& tiles() const { return tiles_; }

    /** @return The large tile's person in Focus; 0 in the grid or with no tiles. */
    quint64 focusedUser() const;

signals:
    void resized();
    void tileClicked(quint64 userId);
    void tileDoubleClicked(quint64 userId);
    void optionsRequested(quint64 userId, const QPoint& globalPos);
    void resumeClicked(quint64 userId);
    void bringBackClicked(quint64 userId);
    void soundClicked(quint64 userId);
    void showPicked(quint64 userId, StreamShow show);

protected:
    void resizeEvent(QResizeEvent*) override { emit resized(); }
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    /** @brief Something clickable on a tile, as last painted; the tile itself comes first, its buttons after. */
    struct Hit {
        enum What { Tile, Options, Resume, BringBack, Sound, ShowScreen, ShowCamera, ShowBoth };
        QRectF rect;
        int index = 0;
        What what = Tile;
    };

    const Hit* hitAt(const QPointF& at) const;
    int focusedIndex() const;
    void framesCame();

    /** @brief The coalesced repaint: only the tiles whose picture is not the one painted. */
    void repaintChanged();

    /** @brief Which frames a tile shows (their QImage::cacheKey), to tell whether it has a new one. */
    struct Shown {
        qint64 main = 0;
        qint64 corner = 0;
        bool operator==(const Shown& o) const { return main == o.main && corner == o.corner; }
    };
    Shown shownFor(const StreamView& s) const;

    void paintTile(QPainter& p, const TileSlot& place);
    void showSwitch(QPainter& p, const StreamView& s, int index, const QPointF& topRight);

    /** @brief Words over the tile where its picture was, and a button under them (Resume, Bring back). */
    void notice(QPainter& p, const QRectF& box, int index, const QString& words, const QString& button, Hit::What what);

    synapsys::voice::VideoFrames* frames_ = nullptr;
    QVector<StreamView> tiles_;
    StreamPanel::Layout layout_ = StreamPanel::Layout::Grid;
    quint64 focused_ = 0;
    bool callMode_ = false;
    QVector<Hit> hits_;

    // The frames as last painted, per tile; what comes between is repainted every 16 ms at most.
    QTimer* repaint_ = nullptr;
    QVector<Shown> shown_;
    int paintedFps_ = 0;
    QRect exposed_;  ///< What the paint in progress covers; tiles outside it draw no pictures.

    // The focused picture's frame rate, counted over a second.
    QElapsedTimer fpsClock_;
    qint64 lastFrame_ = 0;
    int frameCount_ = 0;
    int fps_ = 0;
};
