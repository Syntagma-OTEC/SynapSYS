/**
 * @file RolePicker.h
 * @brief The list a member card's "+" opens: the roles one may give, to tick and add.
 * @author SashexSRB
 *
 * A search field over the roles, grouped under the dividers they sit below,
 * as the card shows them. Only roles the viewer may give are listed: the
 * server refuses the rest, so offering them would only lead to a refusal.
 *
 * A click ticks a role and the list stays open; nothing is given until the
 * add button, or Enter. Enter with nothing ticked adds the role under the
 * cursor, so picking one by keyboard takes no more than it did.
 */

#pragma once

#include <QFrame>
#include <QSet>
#include <QVector>

#include "src/model/Role.h"

class QLineEdit;
class QListWidget;
class QLabel;
class QPushButton;

/**
 * @class RolePicker
 * @brief A popup listing roles to give, filtered as the user types, any number of them ticked.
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
     * @brief Roles were picked; the popup has closed.
     * @param roleIds The roles ticked, highest first; never empty.
     */
    void picked(const QVector<quint64>& roleIds);

protected:
    /** @brief Paints the rounded panel. */
    void paintEvent(QPaintEvent* event) override;

    /** @brief Lets the arrow keys, Space and Enter work from the search field. */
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

    /** @brief The roles ticked, kept while the search hides some of them. */
    QSet<quint64> ticked_;

    /** @brief The cursor was last moved with the arrows: Space ticks, rather than typing a space. */
    bool stepping_ = false;

    QLineEdit*   search_ = nullptr;
    QListWidget* list_   = nullptr;
    QLabel*      none_   = nullptr;
    QLabel*      note_   = nullptr;
    QWidget*     footer_ = nullptr;
    QPushButton* add_    = nullptr;

    /** @brief Shows the rows the search keeps, and a heading only above a kept role. */
    void filter();

    /** @brief Ticks the role on a list row, or unticks it, if it is one. */
    void pickRow(int row);

    /** @brief Says on the add button how many are ticked. */
    void updateAddButton();

    /** @brief Closes the popup and hands over the roles ticked, if there are any. */
    void accept();

    friend class RolePickerDelegate;
};
