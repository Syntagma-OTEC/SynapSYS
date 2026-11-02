#pragma once

#include "StreamPanel.h"
#include "VoiceRoomsPanel.h"

#include <QFrame>
#include <QToolButton>

class QLabel;
class QStackedWidget;
class StreamGrid;

namespace synapsys::voice { class VideoFrames; }

/**
 * @class DmCallPanel
 * @brief A DM call over its conversation (boards DMCallVoice and DMCallVideo).
 *
 * The two faces, large, while only voice goes; the streaming tiles once
 * either shows a camera or a screen, the other's large and one's own in the
 * strip. Under them how it stands, the round controls, and pop out, theater,
 * full screen and the settings.
 */
class DmCallPanel : public QFrame {
    Q_OBJECT

public:
    explicit DmCallPanel(QWidget* parent = nullptr);

    void setFrames(synapsys::voice::VideoFrames* frames);

    /**
     * @brief The two of them; @p peerWaiting while it rings (their face dimmed).
     * @param status The line by the lock: "Ringing… 0:08", "Encrypted end to end · 4:12".
     */
    void setPeople(const VoiceFace& me, const VoiceFace& peer, bool peerWaiting, const QString& peerNote, const QString& status);

    /** @brief The pictures, when any: tiles instead of faces. Empty for the faces. */
    void setTiles(const QVector<StreamView>& tiles, quint64 focused);

    /** @brief The round controls' state, as StreamPanel's. */
    void setControls(const StreamPanel::Controls& controls, bool ringing);

    void setSpeaking(const QSet<quint64>& userIds);

    StreamGrid* grid() const { return grid_; }
    QWidget* shareButton() const { return share_; }
    QWidget* cameraButton() const { return camera_; }

    /** @return Whether the tiles show, and so whether the panel wants the height. */
    bool showsTiles() const;

signals:
    void shareScreenClicked();
    void cameraClicked();
    void microphoneClicked();
    void deafenClicked();
    void endClicked();
    void popOutClicked();
    void theatreClicked();
    void fullScreenClicked();
    void settingsClicked();

private:
    QStackedWidget* stage_ = nullptr;
    class CallFaces* faces_ = nullptr;
    StreamGrid* grid_ = nullptr;
    class ElidedLabel* status_ = nullptr;
    QToolButton* share_ = nullptr;
    QToolButton* camera_ = nullptr;
    QToolButton* mic_ = nullptr;
    QToolButton* deafen_ = nullptr;
    QToolButton* end_ = nullptr;
    QToolButton* popOut_ = nullptr;
    QToolButton* theatre_ = nullptr;
    QToolButton* fullScreen_ = nullptr;
};
