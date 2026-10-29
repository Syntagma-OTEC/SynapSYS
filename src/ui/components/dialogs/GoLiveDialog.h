#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QDialog>

#include <optional>

class QButtonGroup;
class QLineEdit;
class QPushButton;
class QScrollArea;
class ToggleSwitch;

/**
 * @class GoLiveDialog
 * @brief Picks what to show in a streaming channel, and how (board VCGoLive); opened as a pop-up over the window.
 *
 * A whole screen, one window, or a camera, as cards with a small picture
 * each; the quality, never above what the channel allows; the camera beside
 * a screen; its sound, where it can be read; an optional title. Nothing is captured here: the screens' and
 * windows' small pictures are taken once, when their tab opens, and stay on
 * this device. A camera's card shows no picture: looking would turn it on.
 */
class GoLiveDialog : public QDialog {
    Q_OBJECT

public:
    enum class Tab { Screens = 0, Windows = 1, Camera = 2 };

    /**
     * @param channelName Where it goes live.
     * @param videoCap The channel's highest quality: 0 720p30, 1 1080p30, 2 1080p60.
     * @param liveNow How many others are live there now; @param maxStreams how many may be.
     * @param switching Already showing this kind (a screen or window; a camera): what is picked replaces it on the
     *        same stream, without stopping it.
     * @param level The quality picked last; kept when switching, so the stream goes on as it is.
     */
    GoLiveDialog(const QString& channelName, int videoCap, int liveNow, int maxStreams, Tab tab, bool switching = false,
                 int level = 1, QWidget* parent = nullptr);

    /** @return The screen or window picked; nothing on the camera's tab. */
    std::optional<synapsys::voice::VideoSource> screenSource() const;

    /** @return The camera, picked on its tab or beside a screen; nothing otherwise. */
    std::optional<synapsys::voice::VideoSource> cameraSource() const;

    /** @return The quality picked: 0 720p30, 1 1080p30, 2 1080p60. */
    int level() const;

    QString title() const;

private:
    /** @return Whether the app runs on Wayland, where the system's picker chooses what is shared. */
    static bool onWayland();

    void showTab(Tab tab);
    void refreshGoLive();

    Tab tab_ = Tab::Screens;
    QButtonGroup* tabs_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    class SourceGrid* sources_ = nullptr;
    QButtonGroup* quality_ = nullptr;
    ToggleSwitch* sound_ = nullptr;
    QWidget* soundRow_ = nullptr;
    ToggleSwitch* alsoCamera_ = nullptr;
    QWidget* alsoCameraRow_ = nullptr;
    QLineEdit* title_ = nullptr;
    QPushButton* goLive_ = nullptr;
    bool full_ = false;  ///< As many are live as may be.
};
