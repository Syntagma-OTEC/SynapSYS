/**
 * @file SubjectPicker.h
 * @brief The list a channel's permissions open to add roles and members: ticked, then added together.
 * @author SashexSRB
 *
 * A search field over two groups, roles and members, each row with a tick
 * box and a dot: round for a role, square for a member, as the permission
 * list beside it draws them. Only those the viewer may set something for are
 * offered; the server refuses the rest.
 *
 * Nothing is added until the add button, or Enter. Enter with nothing
 * ticked adds the row under the cursor.
 */

#pragma once

#include <QColor>
#include <QFrame>
#include <QSet>
#include <QVector>

#include "src/model/Role.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

/**
 * @class SubjectPicker
 * @brief A popup listing roles and members to tick, filtered as the user types.
 */
class SubjectPicker : public QFrame {
    Q_OBJECT
public:
    /** @brief One role or member that may be picked. */
    struct Candidate {
        synapsys::model::Overwrite who; ///< The role or member; allow and deny unused.
        QString name;                   ///< As shown.
        QString note;                   ///< Shown muted on the right, such as a username; may be empty.
        QColor colour;                  ///< Its dot; invalid for the muted one.
    };

    /**
     * @brief Builds the popup, hidden.
     * @param parent Parent widget.
     */
    explicit SubjectPicker(QWidget* parent = nullptr);

    /**
     * @brief Fills the list and shows it under an anchor.
     * @param roles The roles offered, highest first.
     * @param members The members offered, in the order to show.
     * @param anchor What was clicked, in global coordinates.
     */
    void popUp(const QVector<Candidate>& roles, const QVector<Candidate>& members, const QRect& anchor);

signals:
    /**
     * @brief Roles and members were picked; the popup is closing.
     * @param picked The ones ticked, roles first, in the list's order; never empty.
     */
    void picked(const QVector<synapsys::model::Overwrite>& picked);

    /** @brief The popup closed, picked from or not. */
    void closed();

protected:
    /** @brief Paints the rounded panel. */
    void paintEvent(QPaintEvent* event) override;

    /** @brief Says it closed, however that came about. */
    void hideEvent(QHideEvent* event) override;

    /** @brief Lets the arrow keys, Space and Enter work from the search field. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief One row: a group's heading, or someone who may be picked. */
    struct Row {
        Candidate candidate;
        bool heading = false;
    };

    /** @brief Every row, as filled; the list shows those the search keeps. */
    QVector<Row> rows_;

    /** @brief The rows ticked, by index into rows_, kept while the search hides some of them. */
    QSet<int> ticked_;

    /** @brief The cursor was last moved with the arrows: Space ticks, rather than typing a space. */
    bool stepping_ = false;

    QLineEdit*   search_ = nullptr;
    QListWidget* list_   = nullptr;
    QLabel*      none_   = nullptr;
    QWidget*     footer_ = nullptr;
    QPushButton* add_    = nullptr;

    /** @brief Shows the rows the search keeps, and a heading only above a kept row. */
    void filter();

    /** @brief Ticks the row under a list item, or unticks it, if it is one that can be picked. */
    void pickRow(int listRow);

    /** @brief Says on the add button how many are ticked. */
    void updateAddButton();

    /** @brief Hands over what is ticked, if anything, and closes. */
    void accept();

    friend class SubjectPickerDelegate;
};
