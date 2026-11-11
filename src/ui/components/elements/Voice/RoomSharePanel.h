#pragma once

#include "StreamPanel.h"
#include "VoiceRoomsPanel.h"

#include <QFrame>
#include <QSet>
#include <QVector>

class ElidedLabel;
class QLabel;
class QPushButton;
class StreamGrid;

namespace synapsys::voice { class VideoFrames; }

/**
 * @class RoomSharePanel
 * @brief The screen shared in one's voice room, while one watches it (board VSWatch).
 *
 * Takes the rooms panel's place: Back to rooms, the room with how many are
 * in it and how many watch, its faces with the speaking ring, then the
 * picture as one large tile (its sound and its menu painted on it).
 */
class RoomSharePanel : public QFrame {
    Q_OBJECT

public:
    explicit RoomSharePanel(QWidget* parent = nullptr);

    void setFrames(synapsys::voice::VideoFrames* frames);

    /**
     * @param roomName The room, as its people see it (the lobby's name for the lobby).
     * @param facts What follows it: how many are in it and how many watch.
     * @param faces Who is in it.
     */
    void setRoom(const QString& roomName, const QString& facts, const QVector<VoiceFace>& faces);

    /** @brief The shared screen; a view without a person shows none. */
    void setTile(const StreamView& tile);

    void setSpeaking(const QSet<quint64>& userIds);

    StreamGrid* grid() const { return grid_; }

signals:
    void backClicked();

protected:
    void changeEvent(QEvent* event) override;

private:
    class Faces;

    void retranslate();

    QPushButton* back_ = nullptr;
    ElidedLabel* room_ = nullptr;
    QLabel* facts_ = nullptr;
    Faces* faces_ = nullptr;
    StreamGrid* grid_ = nullptr;
};
