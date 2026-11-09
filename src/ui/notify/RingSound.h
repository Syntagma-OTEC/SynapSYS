/**
 * @file RingSound.h
 * @brief The ring of an incoming DM call.
 */

#pragma once

#include <QObject>

class QSoundEffect;

namespace synapsys::ui {

    /**
     * @class RingSound
     * @brief Rings, again and again, until stopped: on the speakers chosen in Voice and video, at the Sounds volume.
     *
     * The ring is assets/sounds/incoming_call.wav; nothing plays at volume 0 or with the call ring turned off.
     */
    class RingSound : public QObject {
        Q_OBJECT

    public:
        explicit RingSound(QObject* parent = nullptr);

        void start();
        void stop();
        bool ringing() const;

    private:
        QSoundEffect* effect_ = nullptr;
    };
}
