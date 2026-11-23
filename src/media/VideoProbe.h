/**
 * @file VideoProbe.h
 * @brief Finds a video's poster frame, size and length, for sending it.
 * @author SashexSRB
 *
 * Only ever run on the sender's own file, before it is sealed: the frame it
 * finds is sent as an ordinary image, which is all that anyone else's client
 * decodes until they choose to play the video. The file is played without
 * sound until its first frame shows, then let go; a file that shows nothing
 * in time is sent without a poster.
 */

#pragma once

#include <QImage>
#include <QObject>
#include <QString>

class QMediaPlayer;
class QTimer;
class QVideoSink;

namespace synapsys::utils {

    /**
     * @class VideoProbe
     * @brief Looks at one local video, once, and deletes itself when done.
     */
    class VideoProbe : public QObject {
        Q_OBJECT
    public:
        /**
         * @struct Result
         * @brief What was found.
         */
        struct Result {
            bool   ok = false;       ///< Whether it played at all.
            QImage poster;           ///< A frame from near its start; null for none.
            int    width = 0;        ///< Its width in pixels; 0 if unknown.
            int    height = 0;       ///< Its height; 0 if unknown.
            qint64 durationMs = 0;   ///< Its length; 0 if unknown.
        };

        /**
         * @brief Starts looking at a file.
         * @param path The video.
         * @param parent Owner.
         */
        explicit VideoProbe(const QString& path, QObject* parent = nullptr);

        /** @brief How long it waits for a frame before giving up. */
        static constexpr int kTimeoutMs = 8000;

    signals:
        /**
         * @brief Done, one way or the other.
         * @param result What was found.
         */
        void finished(const synapsys::utils::VideoProbe::Result& result);

    private:
        /** @brief Reports, once, and goes. */
        void finish(bool ok);

        QMediaPlayer* player_ = nullptr;
        QVideoSink*   sink_ = nullptr;
        QTimer*       timeout_ = nullptr;
        Result        result_;
        bool          done_ = false;
        int           frames_ = 0;
    };

}
