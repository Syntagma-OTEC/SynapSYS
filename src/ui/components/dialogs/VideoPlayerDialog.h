/**
 * @file VideoPlayerDialog.h
 * @brief Plays a video from a message, once somebody asks it to.
 * @author SashexSRB
 *
 * Nothing decodes a received video until its poster is clicked: then it is
 * fetched if it is not here yet, and played in this window, straight from the
 * sealed file through a SealedFileReader, so nothing decrypted touches the
 * disk. What decodes it is Qt Multimedia's FFmpeg backend, which is why it
 * waits to be asked.
 *
 * Full screen moves the picture into a window of its own, with no parent:
 * window managers make a dialog of the main window's nothing but a dialog,
 * and some will not let one fill the screen.
 */

#pragma once

#include "src/utils/MessageMarkup.h"

#include <QDialog>

class QAudioOutput;
class QIODevice;
class QLabel;
class QMediaPlayer;
class QProgressBar;
class QPushButton;
class QSlider;
class QStackedWidget;
class QVideoWidget;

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

    /** @brief Stops playing before the reader goes. */
    ~VideoPlayerDialog() override;

    /**
     * @brief Stops and closes every player still open.
     *
     * For the end of a login: what they play belongs to it, and the files
     * they read from are about to be cleared.
     */
    static void closeAll();

protected:
    /** @brief Space plays and pauses, the arrows seek, F toggles full screen. */
    void keyPressEvent(QKeyEvent* event) override;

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

    /**
     * @brief Acts on a key, wherever it was pressed.
     * @param key The key.
     * @return Whether it meant something.
     */
    bool handleKey(int key);

    synapsys::utils::MessageMarkup::FileAttachment video_;
    synapsys::utils::MessageMarkup::Attachment poster_;
    bool dm_;
    bool started_ = false;

    QMediaPlayer*   player_ = nullptr;
    QAudioOutput*   audio_ = nullptr;
    QIODevice*      reader_ = nullptr;
    QStackedWidget* pages_ = nullptr;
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

    /** @brief The window the picture fills the screen in; null while it is in the dialog. */
    QWidget*        fullWindow_ = nullptr;
};
