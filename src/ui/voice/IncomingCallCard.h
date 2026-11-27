#pragma once

#include "VoiceRoomsPanel.h"

#include <QFrame>

class QLabel;
class QToolButton;

/** @brief An incoming DM call, at the window's bottom right wherever one is in the app (board DMCallIncoming). */
class IncomingCallCard : public QFrame {
    Q_OBJECT

public:
    /** @param window The app's window: the card lies over its bottom right and follows its size. */
    explicit IncomingCallCard(QWidget* window);

    /** @brief Who calls, and how. @p note: What accepting would end ("Accepting leaves Lounge"); empty for nothing. */
    void setCall(const CallFace& caller, bool video, const QString& note);

    /** @brief How long it has rung, in seconds. */
    void setRingingFor(int seconds);

signals:
    void accepted(bool withCamera);
    void declined();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void place();

    QWidget* window_;
    QLabel* face_ = nullptr;
    QLabel* name_ = nullptr;
    QLabel* kind_ = nullptr;
    QLabel* note_ = nullptr;
    bool video_ = false;
};
