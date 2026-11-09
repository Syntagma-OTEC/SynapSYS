/**
 * @file AudioProbe.h
 * @brief Finds a sound's length, and that it plays here, for sending it.
 * @author SashexSRB
 *
 * Only ever run on the sender's own file, before it is sealed. It is checked
 * as every receiver will check it (AudioSource): a file they would refuse is
 * refused here, so nobody is sent a sound that will not play. Nothing is
 * heard: the player has no output.
 */

#pragma once

#include <QObject>
#include <QString>

class QFile;
class QMediaPlayer;
class QTimer;

namespace synapsys::utils {

    /**
     * @class AudioProbe
     * @brief Looks at one local sound, once, and deletes itself when done.
     */
    class AudioProbe : public QObject {
        Q_OBJECT
    public:
        /** @param path The sound. @param parent Owner. */
        explicit AudioProbe(const QString& path, QObject* parent = nullptr);
        ~AudioProbe() override;

        /** @brief How long it waits for the sound to load before giving up. */
        static constexpr int kTimeoutMs = 8000;

    signals:
        /**
         * @brief Done, one way or the other.
         * @param ok Whether it is a sound played here.
         * @param durationMs Its length; 0 if unknown.
         */
        void finished(bool ok, qint64 durationMs);

    private:
        void finish(bool ok);

        QFile*        file_ = nullptr;
        QMediaPlayer* player_ = nullptr;
        QTimer*       timeout_ = nullptr;
        qint64        duration_ = 0;
        bool          done_ = false;
    };

}
