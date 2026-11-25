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

#include "src/ui/base/popups/TickPickerPopup.h"
#include "src/model/Role.h"

#include <QColor>
#include <QSet>
#include <QVector>

/** @brief A popup listing roles and members to tick, filtered as the user types. */
class SubjectPicker : public synapsys::ui::TickPickerPopup {
    Q_OBJECT
public:
    /** @brief One role or member that may be picked. */
    struct Candidate {
        synapsys::model::Overwrite who; ///< The role or member; allow and deny unused.
        QString name;                   ///< As shown.
        QString note;                   ///< Shown muted on the right, such as a username; may be empty.
        QColor colour;                  ///< Its dot; invalid for the muted one.
    };

    /** @brief Builds the popup, hidden. */
    explicit SubjectPicker(QWidget* parent = nullptr);

    /** @brief Lists @p roles (highest first) and @p members and shows it under @p anchor (global). */
    void popUp(const QVector<Candidate>& roles, const QVector<Candidate>& members, const QRect& anchor);

signals:
    /** @brief Roles and members were picked, roles first in the list's order and never none; the popup is closing. */
    void picked(const QVector<synapsys::model::Overwrite>& picked);

    /** @brief The popup closed, picked from or not. */
    void closed();

protected:
    /** @brief Says it closed, however that came about. */
    void hideEvent(QHideEvent* event) override;

    int rowCount() const override { return int(rows_.size()); }
    bool headingAt(int index) const override { return rows_.at(index).heading; }
    bool keeps(int index, const QString& words) const override;
    QString tipAt(int index) const override;
    Look lookAt(int index) const override;
    QString noneText(bool anyAtAll) const override;

    /** @brief Ticks the row under a list item, or unticks it, if it is one that can be picked. */
    void pickRow(int listRow) override;

    /** @brief Hands over what is ticked, if anything, and closes. */
    void accept() override;

    bool nothingTicked() const override { return ticked_.isEmpty(); }

private:
    /** @brief One row: a group's heading, or someone who may be picked. */
    struct Row {
        Candidate candidate;
        bool heading = false;
    };

    /** @brief Says on the add button how many are ticked. */
    void updateAddButton();

    QVector<Row> rows_;   ///< Every row, as filled; the list shows those the search keeps.
    QSet<int> ticked_;    ///< The rows ticked, by index into rows_, kept while the search hides some of them.
};
