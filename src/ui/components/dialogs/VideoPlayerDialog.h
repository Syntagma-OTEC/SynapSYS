/**
 * @file VideoPlayerDialog.h
 * @brief A window playing a video: one from a message, or one popped out of a channel's viewer.
 * @author SashexSRB
 *
 * What plays is a VideoPlayer (elements/Attachments/VideoPlayer.h); this is
 * only the window around it. A player popped out of a viewer comes in here
 * playing, and can go back the same way.
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QDialog>
#include <QPointer>

class VideoPlayer;

/**
 * @class VideoPlayerDialog
 * @brief A window playing one video attachment.
 */
class VideoPlayerDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Opens the player; the video is fetched first if need be.
     * @param video The video.
     * @param poster Its poster, shown while it arrives; an empty id for none.
     * @param dm Whether it is in a DM.
     * @param parent Parent widget.
     */
    VideoPlayerDialog(const synapsys::utils::MessageMarkup::FileAttachment& video,
                      const synapsys::utils::MessageMarkup::Attachment& poster, bool dm, QWidget* parent = nullptr);

    /**
     * @brief Opens a window around a player that is already playing, taking it over.
     * @param player The player; this window owns it from now on.
     * @param title What the window is called.
     * @param parent Parent widget.
     */
    VideoPlayerDialog(VideoPlayer* player, const QString& title, QWidget* parent = nullptr);

    ~VideoPlayerDialog() override;

    /**
     * @brief Gives its player back, still playing, and closes.
     * @return The player, with no parent; null if it has none any more.
     */
    VideoPlayer* takePlayer();

    /** @return Its player; null if it has none any more. */
    VideoPlayer* player() const;

    /**
     * @brief Stops every player, and closes every window playing one.
     *
     * For the end of a login: what they play belongs to it, and the files
     * they read from are about to be cleared.
     */
    static void closeAll();

protected:
    /** @brief Space plays and pauses, the arrows seek, F toggles full screen. */
    void keyPressEvent(QKeyEvent* event) override;

private:
    /** @brief Puts the player in the window, sized for its video. */
    void adopt(VideoPlayer* player);

    QPointer<VideoPlayer> player_;
};
