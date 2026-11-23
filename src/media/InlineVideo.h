/**
 * @file InlineVideo.h
 * @brief A video or a sound playing in its message's card, in the list, as a media channel plays one.
 * @author SashexSRB
 *
 * The list draws its messages; it holds no widgets. So the player is laid
 * over the card it plays in, and kept there as the list scrolls, grows or
 * is filled again, the card making room under the picture for its controls.
 * One plays at a time: starting another stops it. It goes when its message
 * does, when another conversation is open, or when it is closed; popped
 * out, a video goes on playing in a window of its own. A sound plays in the
 * login's sound queue; its card shows the queue's bar (MediaDock) while it is
 * the one playing, and the sound goes on when the card goes.
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QList>
#include <QObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QString>

class MediaDock;
class SoundQueue;
class QTimer;
class UiMessageView;
class VideoPlayer;

namespace synapsys::controller {

    /**
     * @class InlineVideo
     * @brief Plays a message's video in its card, and keeps the player on it.
     */
    class InlineVideo : public QObject {
        Q_OBJECT
    public:
        /**
         * @param window What a popped-out player's window belongs to.
         * @param parent Owner.
         */
        InlineVideo(QWidget* window, SoundQueue* sounds, QObject* parent = nullptr);
        ~InlineVideo() override;

        /**
         * @brief Plays a video in its card, stopping any other playing in one.
         * @param view The list the message is in.
         * @param index The message.
         * @param fileIndex Which of its files.
         * @param video The video.
         * @param poster Its poster.
         * @param dm Whether it is in a conversation.
         */
        void play(UiMessageView* view, const QModelIndex& index, int fileIndex,
                  const utils::MessageMarkup::FileAttachment& video, const utils::MessageMarkup::Attachment& poster, bool dm);

        /**
         * @brief Plays a sound in its card, stopping anything else playing in one.
         * @param view The list the message is in.
         * @param index The message.
         * @param fileIndex Which of its files.
         * @param sound The sound.
         * @param dm Whether it is in a conversation.
         * @param channelId The channel it is in; empty in a conversation.
         */
        void playSound(UiMessageView* view, const QModelIndex& index, int fileIndex,
                       const utils::MessageMarkup::FileAttachment& sound, bool dm, const QString& channelId);

    signals:
        /** @brief Whether a card shows the sound playing: the sidebar need not, while it does. */
        void cardShowsSound(bool shown);

    public:

        /** @brief Stops the one playing in a card, if any; the card is as it was. */
        void stop();

    protected:
        /** @brief The list's viewport changing size moves the card. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @brief Makes room on the card, and follows the list as it moves. */
        void attach(UiMessageView* view, const QModelIndex& index, int fileIndex);

        /** @return What plays on the card: the video's player or the sound's bar. */
        QWidget* shown() const;

        /** @brief Puts the player on its card, soon: once the list has laid itself out. */
        void schedule();

        /** @brief Puts the player on its card now, or stops it if its message is gone. */
        void place();

        /** @brief Moves the player, still playing, into a window of its own. */
        void popOut();

        /** @brief The card is as it was again, and the list is told; @p player goes or is kept. */
        void release(bool keepPlayer);

        QWidget* window_;
        QPointer<UiMessageView> view_;
        QPersistentModelIndex index_;
        QString messageId_;
        int file_ = -1;
        QString name_;
        QPointer<VideoPlayer> player_;
        QPointer<MediaDock> sound_;
        SoundQueue* sounds_;
        QPointer<QWidget> popOutButton_;
        QPointer<QWidget> closeButton_;
        QTimer* placeTimer_ = nullptr;
        QList<QMetaObject::Connection> watching_;
    };

}
