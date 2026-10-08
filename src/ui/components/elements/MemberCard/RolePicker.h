/**
 * @file RolePicker.h
 * @brief The list a member card's "+" opens: the roles one may give, to pick one.
 * @author SashexSRB
 *
 * A search field over the roles, grouped under the dividers they sit below,
 * as the card shows them. Only roles the viewer may give are listed: the
 * server refuses the rest, so offering them would only lead to a refusal.
 */

#pragma once

#include <QFrame>
#include <QVector>

#include "src/model/Role.h"

class QLineEdit;
class QListWidget;
class QLabel;

/**
 * @class RolePicker
 * @brief A popup listing roles to give, filtered as the user types.
 */
class RolePicker : public QFrame {
    Q_OBJECT
public:
    /**
     * @brief Builds the popup, hidden.
     * @param parent Parent widget.
     */
    explicit RolePicker(QWidget* parent = nullptr);

    /**
     * @brief Fills the list and shows it under an anchor.
     * @param everyRole Every role there is, dividers among them, in any order.
     * @param offered Ids of the roles that may be picked.
     * @param anchor What was clicked, in global coordinates.
     */
    void popUp(const QVector<synapsys::model::RoleDef>& everyRole, const QVector<quint64>& offered, const QRect& anchor);

signals:
    /**
     * @brief A role was picked; the popup has closed.
     * @param roleId The role.
     */
    void picked(quint64 roleId);

protected:
    /** @brief Paints the rounded panel. */
    void paintEvent(QPaintEvent* event) override;

    /** @brief Lets the arrow keys and Enter work from the search field. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief One row: a divider's heading, or a role that may be picked. */
    struct Row {
        QString name;
        quint32 color = 0;
        quint64 roleId = 0;   ///< 0 for a heading.
    };

    /** @brief Every row, as filled; the list shows those the search keeps. */
    QVector<Row> rows_;

    QLineEdit*   search_ = nullptr;
    QListWidget* list_   = nullptr;
    QLabel*      none_   = nullptr;
    QLabel*      note_   = nullptr;

    /** @brief Shows the rows the search keeps, and a heading only above a kept role. */
    void filter();

    /** @brief Picks the role on a list row, if it is one. */
    void pickRow(int row);

    friend class RolePickerDelegate;
};
