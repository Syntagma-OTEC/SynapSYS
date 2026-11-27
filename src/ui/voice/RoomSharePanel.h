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

/** @brief The screen shared in one's voice room, while one watches it (board VSWatch). */
class RoomSharePanel : public QFrame {
    Q_OBJECT

public:
    explicit RoomSharePanel(QWidget* parent = nullptr);

    void setFrames(synapsys::voice::VideoFrames* frames);

    void setRoom(const QString& roomName, const QString& facts, const QVector<CallFace>& faces);

    /** @brief The shared screen; a view without a person shows none. */
    void setTile(const CallFace& tile);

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
