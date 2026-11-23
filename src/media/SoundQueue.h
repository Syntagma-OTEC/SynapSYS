/**
 * @file SoundQueue.h
 * @brief What plays: a queue of sounds and videos, one at a time, wherever one is in the app.
 * @author SashexSRB
 *
 * One for the whole login. A media channel's dock, a message's card and the
 * sidebar's bar are only views of it (MediaDock), so a sound goes on playing
 * when the channel it came from is left. A video does not: it plays in a
 * window of its own while its channel is open, and away from it the queue
 * stops a video playing and passes over those to come.
 *
 * Nothing plays until somebody asks. A sound is fetched if it is not here
 * yet, checked and stripped of its tags (AudioSource), and played straight
 * from the sealed file; any picture track the file claims is turned off, so a
 * cover inside it is never decoded. Nothing is sent to the server while one
 * listens.
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QObject>
#include <QPointer>
#include <QVector>

class QAudioOutput;
class QIODevice;
class QMediaPlayer;
class QWidget;
class VideoPlayerDialog;

/**
 * @class SoundQueue
 * @brief Plays a queue of sounds and videos from media channels and messages.
 */
class SoundQueue : public QObject {
    Q_OBJECT
public:
    /** @brief One thing in the queue. */
    struct Entry {
        QString itemId;                                         ///< The media item, or the message.
        QString title;
        QString by;                                             ///< Who uploaded it.
        QString note;                                           ///< Under the title in place of who uploaded it; empty for that.
        QString channelId;                                      ///< Where it plays from; empty for a conversation.
        bool video = false;
        bool dm = false;                                        ///< Whether it is in a conversation's file store.
        synapsys::utils::MessageMarkup::FileAttachment file;    ///< The sound, or the video.
        synapsys::utils::MessageMarkup::Attachment picture;     ///< Its cover or poster; an empty id for none.
    };

    /** @param window What a video's window belongs to. */
    explicit SoundQueue(QWidget* window, QObject* parent = nullptr);
    ~SoundQueue() override;

    /** @brief Plays @p queue from @p index; shuffled, from @p index, if asked. */
    void play(const QVector<Entry>& queue, int index, bool shuffle = false);

    /** @brief Plays or pauses what is playing. */
    void togglePause();

    /** @brief Stops and lets go of the file; nothing is current any more. */
    void stop();

    /** @brief On to the next in the queue, or stops at its end. */
    void next();

    /** @brief The start of what plays, or the one before it. */
    void previous();

    /** @brief Jumps to @p ms in what plays. */
    void seek(qint64 ms);

    /** @brief The volume, 0 to 100: the video player's too, one setting for what one hears. */
    void setVolume(int volume);
    int volume() const { return volume_; }

    /** @brief What happens at the end: stop, start the queue again, or play the same one again. */
    enum class Loop { Off, All, One };

    /** @brief Off, then all, then one, then off again. */
    void cycleLoop();
    Loop loop() const { return loop_; }

    /** @brief Shuffles what is to come, keeping what plays; off, the order it was given in again. */
    void setShuffle(bool on);
    bool shuffled() const { return shuffled_; }

    /**
     * @brief Whether the channel a video would play from is left: a video playing stops and the queue goes on to
     *        the next sound; while away, videos are passed over.
     */
    void setAway(bool away);

    /**
     * @brief Stops every queue there is.
     *
     * For the end of a login: what they play belongs to it, and the files
     * they read from are about to be cleared.
     */
    static void stopAll();

    const QVector<Entry>& queue() const { return queue_; }
    int index() const { return index_; }

    /** @return What plays or is paused; null for nothing. */
    const Entry* current() const { return index_ >= 0 && index_ < queue_.size() ? &queue_.at(index_) : nullptr; }

    /** @return The item playing or paused; empty for none. */
    QString currentItemId() const { return current() ? current()->itemId : QString(); }

    /** @return Whether it plays right now, a sound here or a video in its window. */
    bool isPlaying() const;

    /** @return Whether a video's window has it. */
    bool inVideoWindow() const { return videoWindow_ != nullptr; }

    /** @return Whether the sound is handed to the player. */
    bool started() const { return started_; }

    qint64 position() const;
    qint64 duration() const;

    /** @return Why it does not play, or how far its file has come; empty while it plays. */
    QString status() const { return status_; }

    /** @return The player, for tests. */
    QMediaPlayer* player() const { return player_; }

signals:
    /** @brief What plays changed: another item, or none. */
    void currentChanged(const QString& itemId);

    /** @brief It started or stopped playing. */
    void playingChanged(bool playing);

    /** @brief Anything a view shows changed: the queue, shuffle, the status, the cover arriving. */
    void changed();

    void positionChanged(qint64 ms);
    void durationChanged(qint64 ms);

private:
    /** @brief Starts the entry at index_: a sound here once it is fetched, a video in its window. */
    void startCurrent();

    /** @brief Hands the sealed sound to the player, if it is here. */
    void startSound();

    /** @brief Lets go of the player's file, and of a video's window. */
    void release();

    /** @brief What plays came to its end: the same again, the next, or the first again, as the loop says. */
    void ended();

    /** @brief The entry from index_ on that may play now: none of the videos while away. -1 for none. */
    int playableFrom(int index, int step) const;

    void setStatus(const QString& status);

    QWidget* window_;
    QVector<Entry> queue_;
    QVector<Entry> given_;   ///< In the order it was given, for shuffle off.
    int index_ = -1;
    bool started_ = false;
    bool shuffled_ = false;
    bool away_ = false;
    Loop loop_ = Loop::Off;
    int volume_ = 80;
    QString status_;

    QMediaPlayer* player_ = nullptr;
    QAudioOutput* audio_ = nullptr;
    QIODevice* reader_ = nullptr;
    QIODevice* sound_ = nullptr;
    QPointer<VideoPlayerDialog> videoWindow_;
};
