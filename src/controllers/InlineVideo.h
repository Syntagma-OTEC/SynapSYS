/**
 * @file InlineVideo.h
 * @brief A video playing in its message's card, in the list, as a media channel plays one.
 * @author SashexSRB
 *
 * The list draws its messages; it holds no widgets. So the player is laid
 * over the card it plays in, and kept there as the list scrolls, grows or
 * is filled again, the card making room under the picture for its controls.
 * One plays at a time: starting another stops it. It goes when its message
 * does, when another conversation is open, or when it is closed; popped
 * out, it goes on playing in a window of its own.
 */

#pragma once

#include "src/utils/MessageMarkup.h"

#include <QList>
#include <QObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QString>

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
        InlineVideo(QWidget* window, QObject* parent = nullptr);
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

        /** @brief Stops the one playing in a card, if any; the card is as it was. */
        void stop();

    protected:
        /** @brief The list's viewport changing size moves the card. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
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
        QPointer<QWidget> popOutButton_;
        QPointer<QWidget> closeButton_;
        QTimer* placeTimer_ = nullptr;
        QList<QMetaObject::Connection> watching_;
    };

}
