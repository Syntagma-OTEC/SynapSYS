/**
 * @file ListItemPanel.h
 * @brief An item of a list, open beside the board: its fields, words, subtasks and what happened to it.
 * @author SashexSRB
 *
 * Status, assignee, due date, repeat and label are changed right here, and
 * subtasks added, ticked and removed, by whoever may change the item; anyone who may vote votes. The panel only shows and asks:
 * what it is told comes back from the server.
 */

#pragma once

#include <QPair>
#include <QStringList>
#include <QVector>
#include "src/ui/components/elements/ChannelViews/SidePanel.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

/**
 * @class ListItemPanel
 * @brief The open item, in the column beside the middle: what it is, and its details, a tab each.
 */
class ListItemPanel : public SidePanel {
    Q_OBJECT
public:
    /** @brief What it shows, already opened and named. */
    struct Data {
        QString title;
        QString body;
        QString source;                                 ///< The channel it was made from a message in, named; empty for none.
        QStringList checklist;
        QVector<bool> checks;
        QVector<QPair<QString, QString>> columns;       ///< Ids and names, in order.
        QString column;
        QVector<QPair<QString, QString>> labels;        ///< Ids and names.
        QString label;
        QVector<QPair<quint64, QString>> members;       ///< Who it may be assigned to: ids and names.
        quint64 assignee = 0;
        QString assigneeName;                           ///< Even when they are not among the members.
        QString due;                                    ///< yyyy-MM-dd; empty for none.
        int repeat = 0;                                 ///< model::lists::Repeat.
        QString nextColumn;                             ///< Where its next copy starts, named, when it repeats.
        QString nextDue;                                ///< When that copy is due, as shown.
        int votes = 0;
        bool voted = false;
        int comments = 0;
        QStringList activity;                           ///< Each line as it reads, newest first.
        bool loading = false;                           ///< Its words are still on their way.
        bool mayChange = false;
        bool mayVote = false;
        bool mayComment = false;
    };

    explicit ListItemPanel(QWidget* parent = nullptr);

    /** @brief Shows an item. */
    void setData(const Data& data);

signals:
    void columnPicked(const QString& columnId);
    void assigneePicked(quint64 userId);
    void duePicked(const QString& due);
    void labelPicked(const QString& labelId);
    void voteToggled(bool on);
    void checkToggled(int index, bool done);
    void subtaskAdded(const QString& words);
    void subtaskRemoved(int index);
    void repeatPicked(int repeat);
    void commentsRequested();
    void sourceRequested();
    void editRequested();
    void deleteRequested();

private:
    /** @brief The due date's menu: a calendar, and none. */
    void pickDue();

    QComboBox*   status_ = nullptr;
    QComboBox*   assignee_ = nullptr;
    QPushButton* due_ = nullptr;
    QComboBox*   label_ = nullptr;
    QPushButton* votes_ = nullptr;
    QLabel*      body_ = nullptr;
    QPushButton* source_ = nullptr;
    QComboBox*   repeat_ = nullptr;
    QLabel*      repeatNote_ = nullptr;
    QLabel*      checklistHeading_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QWidget*     checklist_ = nullptr;
    QVBoxLayout* checklistRows_ = nullptr;
    QLineEdit*   addSubtask_ = nullptr;
    QWidget*     activity_ = nullptr;
    QScrollArea* activityScroll_ = nullptr;
    QVBoxLayout* activityRows_ = nullptr;
    QPushButton* comments_ = nullptr;
    QPushButton* edit_ = nullptr;
    QPushButton* delete_ = nullptr;

    Data data_;
};
