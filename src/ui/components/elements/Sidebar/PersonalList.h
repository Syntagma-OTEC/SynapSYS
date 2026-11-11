/**
 * @file PersonalList.h
 * @brief The left column's Personal tab: the notebooks kept on this device.
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QFrame>
#include <QPoint>
#include <QVector>

class QLabel;
class QStandardItemModel;
class QToolButton;
class QTreeView;

/**
 * @class PersonalList
 * @brief Lists the notebooks, with a way to make one, and says that none of it leaves the device.
 *
 * Names are the user's own, shown as plain text. It only asks: making,
 * renaming, deleting and opening a notebook are NotesController's.
 */
class PersonalList : public QFrame {
    Q_OBJECT

public:
    /** @brief The data a row carries besides its name. */
    enum Role { IdRole = Qt::UserRole + 1, CountRole, WhenRole, ColourRole, OccurrenceRole, TodayRole };

    /** @brief One of the next events of My calendar, under it. */
    struct Upcoming {
        QString eventId;
        qint64  occurrence = 0;
        QString when;        ///< "Today", "Thu", "14 Nov".
        QString title;       ///< "18:00 Dentist".
        QColor  colour;
        bool    today = false;
    };

    explicit PersonalList(QWidget* parent = nullptr);

    /** @return The rows: one per notebook, its id and count in IdRole and CountRole. */
    QStandardItemModel* model() const { return model_; }

    /** @brief Marks the notebook on screen; empty for none. */
    void setCurrent(const QString& notebookId);

    /**
     * @brief What shows when there is nothing to list.
     * @param locked The notes are not open: made under an account that cannot open them here.
     */
    void setState(bool locked);

    /** @brief Marks My calendar as on screen, or not. */
    void setCalendarChosen(bool chosen);

    /** @brief The next few events of My calendar, under it; at most three are shown. */
    void setUpcoming(const QVector<Upcoming>& upcoming);

    /** @brief Re-reads its words after a language switch. */
    void retranslate();

signals:
    void notebookActivated(const QString& notebookId);

    /** @brief The + was clicked: its menu, opened at @p at on screen. */
    void addMenuRequested(const QPoint& at);

    /** @brief A notebook was right-clicked: its menu, opened at @p at on screen. */
    void notebookMenuRequested(const QString& notebookId, const QPoint& at);

    /** @brief My calendar was clicked. */
    void myCalendarActivated();

    /** @brief One of the events under it was clicked. */
    void upcomingActivated(const QString& eventId, qint64 occurrence);

private:
    void refreshEmpty();

    /** @brief Fits the notebooks' list to its rows, so CALENDAR follows them. */
    void refitNotebooks();

    QLabel* heading_ = nullptr;
    QToolButton* add_ = nullptr;
    QTreeView* view_ = nullptr;
    QStandardItemModel* model_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* note_ = nullptr;
    QLabel* calendarHeading_ = nullptr;
    QTreeView* calendarView_ = nullptr;
    QStandardItemModel* calendarModel_ = nullptr;
    bool locked_ = false;
};
