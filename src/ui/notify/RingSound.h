/**
 * @file RingSound.h
 * @brief The ring of an incoming DM call.
 */

#pragma once

#include <QObject>

class QAudioOutput;
class QMediaPlayer;

namespace synapsys::ui {

    /**
     * @class RingSound
     * @brief Rings, again and again, until stopped: on the speakers chosen in Voice and video, at the Sounds volume.
     *
     * The ring is assets/ringtone.mp3; nothing plays at volume 0.
     */
    class RingSound : public QObject {
        Q_OBJECT

    public:
        explicit RingSound(QObject* parent = nullptr);

        void start();
        void stop();
        bool ringing() const;

    private:
        QMediaPlayer* player_ = nullptr;
        QAudioOutput* output_ = nullptr;
    };

}
