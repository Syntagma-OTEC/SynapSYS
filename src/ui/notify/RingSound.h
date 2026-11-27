/**
 * @file RingSound.h
 * @brief The ring of an incoming DM call.
 */

#pragma once

#include <QObject>

class QSoundEffect;

namespace synapsys::ui {

    /** @brief Rings, again and again, until stopped: on the speakers chosen in Voice and video, at the Sounds volume. */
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
