#pragma once

#include <QWidget>

class QHBoxLayout;
class QToolButton;

/** @brief A call's round controls, and its extras row (pop out, theater, full screen, settings) the panel places. */
class CallControlBar : public QWidget {
    Q_OBJECT

public:
    struct State {
        bool sharing = false;     ///< This device shows a screen.
        bool camera = false;      ///< This device shows its camera.
        bool canShare = false;
        bool canCamera = false;
        bool inVoice = false;     ///< Talking along; else only watching.
        bool canSpeak = false;
        bool muted = false;
        bool deafened = false;
        bool theatre = false;     ///< The side columns are hidden.
        bool canPopOut = false;   ///< Someone else's picture is there to pop out or show full screen.
        QString leaveTip;         ///< Leave's tooltip; empty for the default.
    };

    explicit CallControlBar(QWidget* parent);

    void setState(const State& state);

    /** @brief Shows pop out and full screen, and theater, or hides them. */
    void showWindowButtons(bool popOut, bool theatre);

    void insertBeforeLeave(QWidget* widget);

    QWidget* extras() const { return extras_; }

    /** @return What the share and camera menus hang from. */
    QWidget* shareButton() const;
    QWidget* cameraButton() const;

signals:
    void shareClicked();
    void cameraClicked();
    void microphoneClicked();
    void deafenClicked();
    void leaveClicked();
    void popOutClicked();
    void theatreClicked();
    void fullScreenClicked();
    void settingsClicked();

private:
    QHBoxLayout* row_ = nullptr;
    QWidget* extras_ = nullptr;
    QToolButton* share_ = nullptr;
    QToolButton* camera_ = nullptr;
    QToolButton* mic_ = nullptr;
    QToolButton* deafen_ = nullptr;
    QToolButton* leave_ = nullptr;
    QToolButton* popOut_ = nullptr;
    QToolButton* theatre_ = nullptr;
    QToolButton* fullScreen_ = nullptr;
};
