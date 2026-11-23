/**
 * @file VideoPlayer.h
 * @brief Plays one video attachment, wherever it is put: a window of its own, or a channel's viewer.
 * @author SashexSRB
 *
 * Nothing decodes a received video until somebody asks for it: then it is
 * fetched if it is not here yet, and played straight from the sealed file
 * through a SealedFileReader, so nothing decrypted touches the disk. What
 * decodes it is Qt Multimedia's FFmpeg backend, which is why it waits to be
 * asked.
 *
 * Full screen moves the picture into a window of its own, with no parent:
 * window managers make a dialog of the main window's nothing but a dialog,
 * and some will not let one fill the screen. The player itself may move too,
 * from a viewer into a window and back, and keeps playing as it goes.
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QWidget>

class QAudioOutput;
class QHBoxLayout;
class QIODevice;
class QLabel;
class QMediaPlayer;
class QProgressBar;
class QPushButton;
class QSlider;
class QStackedWidget;
class QVideoWidget;

/**
 * @class VideoPlayer
 * @brief A video, its picture and its controls: play, position, time, volume, save and full screen.
 */
class VideoPlayer : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Starts fetching the video, and plays it once it is here.
     * @param video The video.
     * @param poster Its poster, shown while it arrives; an empty id for none.
     * @param dm Whether it is in a DM.
     * @param parent Parent widget.
     */
    VideoPlayer(const synapsys::utils::MessageMarkup::FileAttachment& video,
                const synapsys::utils::MessageMarkup::Attachment& poster, bool dm, QWidget* parent = nullptr);

    /** @brief Stops playing before the reader goes. */
    ~VideoPlayer() override;

    /**
     * @brief Stops every player there is.
     *
     * For the end of a login: what they play belongs to it, and the files
     * they read from are about to be cleared.
     */
    static void stopAll();

    /** @return The video it plays. */
    const synapsys::utils::MessageMarkup::FileAttachment& video() const { return video_; }

    /** @return The size the video would like to be shown at. */
    QSize naturalSize() const;

    /** @brief Pauses it, if it is playing. */
    void pause();

    /**
     * @brief Controls for a narrow place, as a message's card: icons for words, and Save left to the card.
     *
     * The time and the volume go when there is no room for them.
     */
    void setCompact(bool compact);

    /** @brief A button of the place it is in, at the end of its controls. */
    void addControl(QWidget* control);

    /** @return How tall its controls are in a narrow place: what a card makes room for under the picture. */
    static constexpr int kCompactControlsHeight = 40;

    /**
     * @brief Acts on a key, wherever it was pressed.
     * @param key The key.
     * @return Whether it meant something: space plays and pauses, the arrows seek, F toggles full screen.
     */
    bool handleKey(int key);

signals:
    /** @brief It played to its end. */
    void ended();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

    /** @brief The same keys in full screen, and a double click on the picture toggling it. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief Starts playing once the file is here, or shows how far it has got. */
    void refresh();

    /** @brief Hands the sealed file to the player and starts it. */
    void start();

    /** @brief Shows why it cannot play; saving it stays possible. */
    void fail(const QString& why);

    /** @brief Re-reads the position line. */
    void updateTime();

    /** @brief Moves the picture into a full-screen window of its own, or back. */
    void toggleFullScreen();

    /** @brief What shows of the controls, for the width it has. */
    void fitControls();

    synapsys::utils::MessageMarkup::FileAttachment video_;
    synapsys::utils::MessageMarkup::Attachment poster_;
    bool dm_;
    bool started_ = false;
    bool compact_ = false;

    QMediaPlayer*   player_ = nullptr;
    QAudioOutput*   audio_ = nullptr;
    QIODevice*      reader_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QHBoxLayout*    controls_ = nullptr;
    QLabel*         waitPicture_ = nullptr;
    QLabel*         waitText_ = nullptr;
    QProgressBar*   waitBar_ = nullptr;
    QVideoWidget*   screen_ = nullptr;
    QPushButton*    play_ = nullptr;
    QSlider*        position_ = nullptr;
    QLabel*         time_ = nullptr;
    QSlider*        volume_ = nullptr;
    QPushButton*    save_ = nullptr;
    QPushButton*    fullScreen_ = nullptr;

    /** @brief The window the picture fills the screen in; null while it is here. */
    QWidget*        fullWindow_ = nullptr;
};
