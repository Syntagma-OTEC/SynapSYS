/**
 * @file SchedulingPanel.h
 * @brief Beside a scheduling channel's poll: its best times, who has answered and who has not, and earlier polls.
 * @author SashexSRB
 *
 * As the board has it: the best times ranked, the first outlined with a way to
 * make it an event; how many answered of how many could, those not yet, and
 * "Remind them" for whoever may. Under them, polls before this one and their
 * best time, and closing this one. What is shown comes from the controller;
 * what is done here is only asked for.
 */

#pragma once

#include <QString>
#include <QVector>
#include "src/ui/components/elements/ChannelViews/SidePanel.h"

class QLabel;
class QPushButton;
class QVBoxLayout;

/**
 * @class SchedulingPanel
 * @brief The best times of a poll and who has said, and the polls before it: a tab each.
 */
class SchedulingPanel : public SidePanel {
    Q_OBJECT
public:
    /** @brief One best time: when, and how many are free in it. */
    struct Best {
        QString when;       ///< "Saturday 17 Oct, 19:00–21:30"
        QString detail;     ///< "10 of 12 free · missing kai, admin"
    };

    /** @brief An earlier poll: what it asked, and what it found. */
    struct Past {
        QString title;
        QString detail;     ///< "12 Oct · best: Sat 17, 19:00–21:30 · 10 of 12"
    };

    /** @brief What the panel shows. */
    struct Data {
        bool    hasPoll = false;
        QVector<Best> best;
        QString createEvent;   ///< "Create event in #events"; empty when there is nowhere to.
        int     answered = 0;
        int     couldAnswer = 0;
        QString notYet;        ///< "Not yet: pip, max and 4 more"; empty for everyone answered.
        bool    mayRemind = false;
        bool    remindEnabled = false;
        QString remindNote;    ///< "Reminded at 14:02 · again from 02:02"
        bool    mayClose = false;
        QVector<Past> past;
    };

    explicit SchedulingPanel(QWidget* parent = nullptr);

    void setData(const Data& data);

signals:
    /** @brief The first best time is to become an event. */
    void createEventRequested();

    void remindRequested();
    void closePollRequested();

private:
    int          results_ = 0;
    int          earlier_ = 1;
    QWidget*     bestBox_ = nullptr;
    QVBoxLayout* bestRows_ = nullptr;
    QLabel*      noBest_ = nullptr;
    QWidget*     answeredBox_ = nullptr;
    QLabel*      answeredHeading_ = nullptr;
    QLabel*      notYet_ = nullptr;
    QPushButton* remind_ = nullptr;
    QLabel*      remindNote_ = nullptr;
    QWidget*     pastBox_ = nullptr;
    QVBoxLayout* pastRows_ = nullptr;
    QPushButton* close_ = nullptr;
};
