/**
 * @file SchedulingView.h
 * @brief What a scheduling channel shows in the middle: its poll's days by half hours, mine or everyone's.
 * @author SashexSRB
 *
 * A column a day and a row a half hour, in this device's time, whatever time
 * zone the poll was asked in. "My times" shows when this account said it is
 * free, and is painted by clicking or dragging over the half hours; "Everyone"
 * colours each half hour by how many are free in it, with the count in it and
 * the best time outlined. What to show comes from the controller; what is done
 * here is only asked for.
 */

#pragma once

#include "src/model/Scheduling.h"

#include <QByteArray>
#include <QDate>
#include <QTime>
#include <QVector>
#include <QWidget>

class QLabel;
class QScrollArea;
class QStackedWidget;
class AvailabilityGrid;
class AvailabilityLegend;

/**
 * @class SchedulingView
 * @brief A poll's half hours: painted with this account's, or coloured by everyone's.
 */
class SchedulingView : public QWidget {
    Q_OBJECT
public:
    /** @brief The views it has, in the order the bar offers them. */
    enum class Mode { Mine, Everyone };

    explicit SchedulingView(QWidget* parent = nullptr);

    /** @brief Shows a poll's half hours, laid out in this device's time; nothing marked yet. */
    void setPoll(const QVector<synapsys::model::scheduling::Run>& runs);

    /** @brief How many are free in each half hour, and how many answered. */
    void setCounts(const QVector<int>& counts, int answered);

    /** @brief When this account is free, as a bitmap over the half hours. */
    void setMine(const QByteArray& bitmap);

    /** @brief The best stretch, outlined in "Everyone"; none for none. */
    void setBest(const synapsys::model::scheduling::Best& best);

    void setMode(Mode mode);
    Mode mode() const { return mode_; }

    /** @brief Whether this account may paint its times: it may answer, and the poll is open. */
    void setEditable(bool editable);

    /** @brief Words in place of the poll: why there is none to show. Empty shows it. */
    void showMessage(const QString& words);

signals:
    /** @brief This account painted its times: all of them, as a bitmap. */
    void mineChanged(const QByteArray& bitmap);

private:
    QStackedWidget*     pages_ = nullptr;
    QWidget*            gridPage_ = nullptr;
    QScrollArea*        scroll_ = nullptr;
    AvailabilityGrid*   grid_ = nullptr;
    AvailabilityLegend* legend_ = nullptr;
    QLabel*             message_ = nullptr;

    QVector<synapsys::model::scheduling::Run> runs_;
    QVector<QDate> days_;          ///< The columns.
    QVector<QTime> times_;         ///< The rows.
    QVector<int>   cells_;         ///< Row by row, a column at a time: the half hour there, or -1.
    QVector<int>   counts_;
    int            answered_ = 0;
    QByteArray     mine_;
    synapsys::model::scheduling::Best best_;
    Mode           mode_ = Mode::Everyone;
    bool           editable_ = false;

    friend class AvailabilityGrid;
    friend class AvailabilityLegend;
};
