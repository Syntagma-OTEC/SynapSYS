/**
 * @file WatchView.h
 * @brief Watch together in a streaming channel: the video, played here in step with everyone in the call.
 * @author SashexSRB
 *
 * Its own copy of the video is fetched and played straight from the sealed
 * file, checked as any received video is (VideoSniff). Where it should be
 * is the server's: the position at a time, and whether it plays; this view
 * follows it, and jumps when it has drifted more than kDrift from it. What
 * the buttons do is only asked for: the server says what happened.
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QFrame>

class ElidedLabel;
class QAudioOutput;
class QIODevice;
class QLabel;
class QMediaPlayer;
class QProgressBar;
class QPushButton;
class QSlider;
class QStackedWidget;
class QTimer;
class QVideoWidget;
class ToggleSwitch;

/**
 * @class WatchView
 * @brief One Watch together session as this device plays it.
 */
class WatchView : public QFrame {
    Q_OBJECT
public:
    /** @brief The session as the server last said it, made ready to show. */
    struct Session {
        QString itemId;
        QString title;
        QString line;                                           ///< Under the title: from where, started by whom, how many are in step.
        bool mayView = false;                                   ///< Whether this account sees the media channel it is from.
        synapsys::utils::MessageMarkup::FileAttachment video;
        synapsys::utils::MessageMarkup::Attachment poster;
        bool host = false;
        bool mayStop = false;                                   ///< The host, or a moderator.
        bool mayPause = false;                                  ///< The host, or anyone while the switch is on.
        bool everyonePause = false;
        bool playing = false;
        qint64 positionMs = 0;                                  ///< Where it was at atLocalMs.
        qint64 atLocalMs = 0;                                   ///< That moment, on this device's clock.
        qint64 durationMs = 0;
    };

    /** @brief How far from where it should be it may drift before it jumps there. */
    static constexpr qint64 kDrift = 300;

    explicit WatchView(QWidget* parent = nullptr);
    ~WatchView() override;

    /** @brief Shows a session: another video is fetched and started, the same one follows where it should be. */
    void setSession(const Session& session);

    /** @brief Stops and lets go of the file: the session is over. */
    void clear();

    /** @return The player, for tests. */
    QMediaPlayer* player() const { return player_; }

    /**
     * @brief The picture in a window of its own: full screen, or popped out beside the app. It keeps playing as
     *        it goes; Escape, closing the window or Bring back puts it back here.
     */
    void openWindow(bool fullScreen);
    void bringBack();

    /** @return Whether the picture is in a window of its own. */
    bool inWindow() const { return window_ != nullptr; }

protected:
    /** @brief The window's keys, its closing, and a double click on the picture switching full screen. */
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    /** @brief Play or pause for everyone was clicked. */
    void playRequested(bool play);

    /** @brief The host moved the position. */
    void seekRequested(qint64 positionMs);

    void everyonePauseToggled(bool on);
    void pickRequested();
    void stopRequested();

    /** @brief How far this copy is: "loading" with a percent, "ready" or "failed". */
    void loadChanged(const QString& load, int percent);

    /** @brief It played to its end here. */
    void ended();

private:
    /** @brief Starts playing once the file is here, or shows how far it has got. */
    /** @return Whether this device is to fetch and play the video of the session: the host's, or one asked for. */
    bool wanted() const;

    void refreshFile();
    void start();
    void release();

    /** @brief Where it should be now. */
    qint64 expected() const;

    /** @brief Follows where it should be: plays or pauses, and jumps if it drifted too far. */
    void follow();

    void showTime();
    void showMessage(const QString& words, bool progress);
    void report(const QString& load, int percent);

    Session session_;
    bool started_ = false;
    QString lastLoad_;
    int lastPercent_ = -1;

    QMediaPlayer* player_ = nullptr;
    QAudioOutput* audio_ = nullptr;
    QIODevice* reader_ = nullptr;
    QTimer* follower_ = nullptr;

    ElidedLabel* title_ = nullptr;
    ElidedLabel* line_ = nullptr;
    QPushButton* pick_ = nullptr;
    QPushButton* stop_ = nullptr;
    QStackedWidget* screen_ = nullptr;
    QVideoWidget* video_ = nullptr;
    QLabel* message_ = nullptr;
    QWidget* ask_ = nullptr;       ///< "Watch", shown until the video of the session is asked for.
    QString accepted_;             ///< The item this device was told to watch, by its host role or by pressing Watch.
    QWidget* away_ = nullptr;      ///< Where the picture was, while it is in its window.
    QWidget* window_ = nullptr;    ///< That window; null while the picture is here.
    QProgressBar* progress_ = nullptr;
    QPushButton* play_ = nullptr;
    QSlider* position_ = nullptr;
    QLabel* at_ = nullptr;
    QLabel* length_ = nullptr;
    QSlider* volume_ = nullptr;
    QLabel* everyoneLabel_ = nullptr;
    ToggleSwitch* everyone_ = nullptr;
};
