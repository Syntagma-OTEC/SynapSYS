#pragma once

#include "StreamPanel.h"
#include "VoiceRoomsPanel.h"

#include <QFrame>
#include <QToolButton>

class QLabel;
class QStackedWidget;
class StreamGrid;
class CallComparePanel;

namespace synapsys::voice { class VideoFrames; }

/** @brief A DM call over its conversation (boards DMCallVoice and DMCallVideo). */
class DmCallPanel : public QFrame {
    Q_OBJECT

public:
    explicit DmCallPanel(QWidget* parent = nullptr);

    void setFrames(synapsys::voice::VideoFrames* frames);

    /** @brief The two of them; @p peerWaiting while it rings (their face dimmed). */
    void setPeople(const CallFace& me, const CallFace& peer, bool peerWaiting, const QString& peerNote, const QString& status);

    /** @brief The pictures, when any: tiles instead of faces. Empty for the faces. */
    void setTiles(const QVector<CallFace>& tiles, quint64 focused);

    /** @brief The round controls' state; while @p ringing only voice is offered. */
    void setControls(CallControlBar::State controls, bool ringing);

    void setSpeaking(const QSet<quint64>& userIds);

    StreamGrid* grid() const { return grid_; }
    CallControlBar* controls() const { return bar_; }

    /** @return Whether the tiles show, and so whether the panel wants the height. */
    bool showsTiles() const;

    /** @return "Compare safety words" among the controls (board CallCompare). */
    QToolButton* compareButton() const { return compare_; }

    /** @return The panel it opens, beside the faces. */
    CallComparePanel* comparePanel() const { return comparePanel_; }

    /** @brief Offers "Compare safety words": only in a conversation's own call whose keys are pinned. */
    void setCompareAvailable(bool available);

    /** @brief Shows or hides the compare panel. */
    void showCompare(bool shown);

    /** @return Whether the compare panel shows. */
    bool comparing() const;

    QSize sizeHint() const override;
    bool eventFilter(QObject* watched, QEvent* event) override;

protected:
    void resizeEvent(QResizeEvent* event) override;

signals:
    void compareClicked();

private:
    QStackedWidget* stage_ = nullptr;
    class CallFaces* faces_ = nullptr;
    StreamGrid* grid_ = nullptr;
    class ElidedLabel* status_ = nullptr;
    CallControlBar* bar_ = nullptr;
    QToolButton* compare_ = nullptr;
    CallComparePanel* comparePanel_ = nullptr;
    class QScrollArea* compareScroll_ = nullptr;   ///< Holds the panel: a short window scrolls it, the call keeps its height.
    bool pictures_ = false;   ///< Pictures on the stage, not faces.
    int wantedHeight_ = 340;  ///< The height faces and the compare panel want together.

    /** @brief Beside the faces, or across a narrow call alone; and the panel's height to hold it. */
    void refit();
};
