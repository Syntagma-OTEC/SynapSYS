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

#include "src/ui/base/popups/TickPickerPopup.h"
#include "src/model/Role.h"

#include <QSet>
#include <QVector>

class QLabel;

/** @brief A popup listing roles to give, filtered as the user types, any number of them ticked. */
class RolePicker : public synapsys::ui::TickPickerPopup {
    Q_OBJECT
public:
    /** @brief Builds the popup, hidden. */
    explicit RolePicker(QWidget* parent = nullptr);

    /** @brief Lists @p offered of @p everyRole (dividers among them, any order) and shows it under @p anchor (global). */
    void popUp(const QVector<synapsys::model::RoleDef>& everyRole, const QVector<quint64>& offered, const QRect& anchor);

signals:
    /** @brief Roles were picked, highest first and never none; the popup has closed. */
    void picked(const QVector<quint64>& roleIds);

protected:
    int rowCount() const override { return int(rows_.size()); }
    bool headingAt(int index) const override { return rows_.at(index).roleId == 0; }
    bool keeps(int index, const QString& words) const override { return rows_.at(index).name.contains(words, Qt::CaseInsensitive); }
    QString tipAt(int index) const override;
    Look lookAt(int index) const override;
    QString noneText(bool anyAtAll) const override;

    /** @brief The note under the buttons only when there is anything to give. */
    void filtered(bool anyAtAll) override;

    /** @brief Ticks the role on a list row, or unticks it, if it is one. */
    void pickRow(int row) override;

    /** @brief Closes the popup and hands over the roles ticked, if there are any. */
    void accept() override;

    bool nothingTicked() const override { return ticked_.isEmpty(); }

private:
    /** @brief One row: a divider's heading, or a role that may be picked. */
    struct Row {
        QString name;
        quint32 color = 0;
        quint64 roleId = 0;   ///< 0 for a heading.
    };

    /** @brief Says on the add button how many are ticked. */
    void updateAddButton();

    QVector<Row> rows_;       ///< Every row, as filled; the list shows those the search keeps.
    QSet<quint64> ticked_;    ///< The roles ticked, kept while the search hides some of them.
    QLabel* note_ = nullptr;
};
