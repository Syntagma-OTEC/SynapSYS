/**
 * @file NotificationSound.h
 * @brief The one notification sound, played as the sound settings allow and never more than once every 2 seconds.
 * @author SashexSRB
 */

#pragma once

#include "src/utils/SoundPrefs.h"

#include <QElapsedTimer>
#include <QObject>

class QAudioOutput;
class QMediaPlayer;

namespace synapsys::ui {

    /**
     * @class NotificationSound
     * @brief Plays the bundled beep; one for the whole app.
     */
    class NotificationSound : public QObject {
        Q_OBJECT

    public:
        /** @brief The least time between two sounds, so a busy channel is not a drum roll. */
        static constexpr int kMinGapMs = 2000;

        /** @return The app's one; made on first use, gone with the application. */
        static NotificationSound& shared();

        /**
         * @brief Plays the sound for @p kind, if the settings play it and none played in the last 2 seconds.
         * @return Whether it played.
         */
        bool play(utils::SoundPrefs::Kind kind);

        /** @brief Plays it now at the set volume, whatever the toggles say: the settings' Play button. */
        void test();

    private:
        explicit NotificationSound(QObject* parent);
        void start();

        QMediaPlayer* player_ = nullptr;
        QAudioOutput* output_ = nullptr;
        QElapsedTimer last_;
    };

}
