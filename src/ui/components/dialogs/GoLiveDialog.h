#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QDialog>

#include <optional>

class QButtonGroup;
class QLineEdit;
class QListWidget;
class QPushButton;
class ToggleSwitch;

/**
 * @class GoLiveDialog
 * @brief Picks what to show in a streaming channel, and how (board VCGoLive).
 *
 * A whole screen, one window, or a camera; the quality, never above what the
 * channel allows; the camera beside a screen; an optional title. Nothing is
 * captured here: the screens' small pictures are taken once, when the dialog
 * opens, and only on this device.
 */
class GoLiveDialog : public QDialog {
    Q_OBJECT

public:
    enum class Tab { Screens = 0, Windows = 1, Camera = 2 };

    /**
     * @param channelName Where it goes live.
     * @param videoCap The channel's highest quality: 0 720p30, 1 1080p30, 2 1080p60.
     * @param liveNow How many are live there now; @param maxStreams how many may be.
     */
    GoLiveDialog(const QString& channelName, int videoCap, int liveNow, int maxStreams, Tab tab, QWidget* parent = nullptr);

    /** @return The screen or window picked; nothing on the camera's tab. */
    std::optional<synapsys::voice::VideoSource> screenSource() const;

    /** @return The camera, picked on its tab or beside a screen; nothing otherwise. */
    std::optional<synapsys::voice::VideoSource> cameraSource() const;

    /** @return The quality picked: 0 720p30, 1 1080p30, 2 1080p60. */
    int level() const;

    QString title() const;

private:
    void showTab(Tab tab);
    void refreshGoLive();

    Tab tab_ = Tab::Screens;
    QButtonGroup* tabs_ = nullptr;
    QListWidget* sources_ = nullptr;
    QButtonGroup* quality_ = nullptr;
    ToggleSwitch* alsoCamera_ = nullptr;
    QWidget* alsoCameraRow_ = nullptr;
    QLineEdit* title_ = nullptr;
    QPushButton* goLive_ = nullptr;
    QString channelName_;
    bool full_ = false;  ///< As many are live as may be.
};
