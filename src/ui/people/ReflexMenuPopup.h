/**
 * @file ReflexMenuPopup.h
 * @brief The list a reflex's dropdown of roles opens: one role at a time, or several with Apply.
 * @author SashexSRB
 *
 * It opens right under the dropdown and as wide as it. Each row is a mark,
 * the role's colour and its name; the marks start as the roles this account
 * holds. One at a time, a click picks and closes. Several, clicks tick and
 * untick, and Apply hands over everything ticked, none too.
 *
 * Painted whole, rows and buttons, so it looks as the dropdown's design
 * draws it. Role names come from the server and are painted as plain text,
 * never read as markup.
 */

#pragma once

#include "src/ui/base/popups/FloatingPopup.h"
#include <QSet>
#include <QVector>

#include "src/model/Role.h"

/**
 * @class ReflexMenuPopup
 * @brief A popup of roles to pick from, as a dropdown under a reflex's post shows them.
 */
class ReflexMenuPopup : public synapsys::ui::FloatingPopup {
    Q_OBJECT
public:
    explicit ReflexMenuPopup(QWidget* parent = nullptr);

    /**
     * @brief Fills it and shows it under the dropdown.
     * @param everyRole Every role there is: names and colours for the ones offered.
     * @param offered The dropdown's roles, in its order; one gone since it was posted is left out.
     * @param held The roles this account holds; those of the dropdown start marked.
     * @param several Several at a time, rather than one.
     * @param anchor The dropdown, in global coordinates.
     */
    void popUp(const QVector<synapsys::model::RoleDef>& everyRole, const QVector<quint64>& offered,
               const QVector<quint64>& held, bool several, const QRect& anchor);

signals:
    /** @brief What was picked, in the dropdown's order; the popup has closed. */
    void picked(const QVector<quint64>& roleIds);

    /** @brief It closed, picked from or not. */
    void closed();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    /** @brief One role it offers. */
    struct Row {
        quint64 id = 0;
        QString name;
        quint32 color = 0;
    };

    /** @return The panel: inside the shadow around it. */
    QRect panel() const;

    /** @return Row @p i where it is now, scrolled; null when out of sight. */
    QRect rowRect(int i) const;

    /** @return The rows' window, inside the panel's padding. */
    QRect rowsArea() const;

    QRect cancelRect() const;
    QRect applyRect() const;

    /** @return The row at @p pos; -1 for none. */
    int rowAt(const QPoint& pos) const;

    /** @brief A row clicked or chosen by key: one at a time it is picked; several, it is ticked or unticked. */
    void choose(int row);

    /** @brief Hands over what is ticked, and closes. */
    void apply();

    /** @brief Scrolls so row @p i is in sight. */
    void reveal(int i);

    QVector<Row> rows_;
    QSet<quint64> ticked_;
    bool several_ = false;
    int current_ = -1;   ///< The row under the pointer or the keys.
    int scroll_ = 0;     ///< How far the rows are scrolled, in pixels.
    int shown_ = 0;      ///< Rows in sight at once.
    QPoint pointer_ { -1, -1 };
};
