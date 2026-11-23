/**
 * @file RolesEditorDialog.h
 * @brief Editing a Roles channel: what it says, and its groups of roles.
 * @author SashexSRB
 *
 * Each group has a name, a rule for how many of its roles a member may hold
 * and its roles, as chips with an X. Only roles members may pick are offered;
 * a role sits in one group of the page. Groups are dragged into their order.
 * The server checks all of it again when it is saved.
 */
#pragma once

#include "RolesView.h"

#include <QDialog>
#include <QJsonArray>
#include <QList>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

class RolesEditorGroup;

class RolesEditorDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief A role the page holds or may hold: its id, name and colour, and whether "Add a role" offers it. */
    struct Choice {
        quint64 id = 0;
        QString name;
        quint32 color = 0;
        bool offered = true;   ///< Members may pick it; one on the page that they no longer may is named, not offered.
    };

    /**
     * @param title Its heading now; empty for the app's own.
     * @param description What the page says now.
     * @param groups Its groups now; their roles' lines about them come with them.
     * @param choices The roles on the page and the ones members may pick, highest first; "Add a role" offers the latter.
     */
    RolesEditorDialog(const QString& title, const QString& description, const QList<RolesView::Group>& groups, const QList<Choice>& choices,
                      QWidget* parent = nullptr);

    /** @return Its heading; empty for the app's own. */
    QString title() const;

    /** @return What the page is to say. */
    QString description() const;

    /** @return The groups as MAGIC_ROLEMENU_SAVE takes them. */
    QJsonArray groupsJson() const;

private:
    friend class RolesEditorGroup;

    /** @brief Adds a group at the end. */
    RolesEditorGroup* addGroup(const RolesView::Group& group);

    /** @brief Moves a group being dragged to where the pointer is, among the others. */
    void dragGroup(RolesEditorGroup* group, int globalY);

    /** @return Whether a role is in any group already. */
    bool onPage(quint64 roleId) const;

    /** @return How many roles the page holds. */
    int rolesOnPage() const;

    /** @brief The count over the groups, what may still be added, and whether it can be saved. */
    void refresh();

    QList<Choice> choices_;
    QLineEdit* title_ = nullptr;
    QLineEdit* description_ = nullptr;
    QLabel* groupsLabel_ = nullptr;
    QVBoxLayout* groupsBox_ = nullptr;
    QList<RolesEditorGroup*> groups_;
    QPushButton* addGroup_ = nullptr;
    QPushButton* save_ = nullptr;
};
