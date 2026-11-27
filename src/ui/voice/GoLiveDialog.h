#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QDialog>
#include <QHash>
#include <QPixmap>
#include <QSet>

#include <optional>

class QButtonGroup;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class ToggleSwitch;

/**
 * @brief Picks what to show in a streaming channel, and how (board VCGoLive); opened as a pop-up over the window.
 *
 * A whole screen, one window, or a camera, as cards with a small picture
 * each; the quality, never above what the channel allows; the camera beside
 * a screen; its sound, where it can be read; an optional title. Nothing is captured here: the screens' and
 * windows' small pictures are taken when their tab opens, a window's off the GUI thread, each shown as it is
 * ready, and kept for as long as the dialog is open; they stay on this device. A camera's card shows no
 * picture: looking would turn it on.
 */
class GoLiveDialog : public QDialog {
    Q_OBJECT

public:
    enum class Tab { Screens = 0, Windows = 1, Camera = 2 };

    /** @brief @p videoCap: The channel's highest quality: 0 720p30, 1 1080p30, 2 1080p60. */
    GoLiveDialog(const QString& channelName, int videoCap, int liveNow, int maxStreams, Tab tab, bool switching = false,
                 int level = 1, QWidget* parent = nullptr);

    /** @return The screen or window picked; nothing on the camera's tab. */
    std::optional<synapsys::voice::VideoSource> screenSource() const;

    /** @return The camera, picked on its tab or beside a screen; nothing otherwise. */
    std::optional<synapsys::voice::VideoSource> cameraSource() const;

    /** @return The quality picked: 0 720p30, 1 1080p30, 2 1080p60. */
    int level() const;

    QString title() const;

    /** @brief Makes it the picker for a voice room's screen (board VSPicker): a screen or a window, no camera and no title. */
    void forRoom(const QString& where, const QString& note);

private:
    /** @return Whether the app runs on Wayland, where the system's picker chooses what is shared. */
    static bool onWayland();

    void showTab(Tab tab);
    void refreshGoLive();

    /** @brief Takes the screens' pictures that are not kept yet, one at a time so the dialog is drawn between. */
    void captureScreens();

    /** @brief Starts a worker for each of @p windows whose picture is not kept or on its way. */
    void captureWindows(const QList<quint64>& windows);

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
    QLabel* heading_ = nullptr;
    QLabel* where_ = nullptr;
    QLabel* titleSection_ = nullptr;
    QLabel* titleOptional_ = nullptr;
    QLabel* count_ = nullptr;
    bool room_ = false;  ///< A voice room's screen: see forRoom().
    bool full_ = false;  ///< As many are live as may be.

    /** @brief The pictures taken, kept so a tab clicked again takes none; a window that gave none is kept as null. */
    QHash<int, QPixmap> screenPictures_;
    QHash<quint64, QPixmap> windowPictures_;
    QSet<quint64> capturing_;
};
