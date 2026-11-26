/**
 * @file RolesSection.h
 * @brief The server settings section for creating, editing, ordering and deleting roles.
 * @author SashexSRB
 *
 * The roles on the left, highest first; the selected one's name, colour,
 * flags and permissions on the right. What the section offers follows the
 * rules the server enforces: a role above the actor's own top is read-only,
 * the owner role always is, @everyone keeps its name and only ever changes
 * permissions, and a permission the actor does not hold cannot be handed out.
 *
 * Dividers sit among the roles as headings: a divider has only a name, and
 * the editor shows how it heads the roles below it on member cards. A role
 * made to look like one, before there were dividers, can be turned into one.
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include <QHash>
#include <QJsonObject>
#include <QVector>

#include "src/model/Role.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class SaveBar; class SettingsCard; class SettingsRow; }

class AdminUserModel;
class QAbstractButton;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QScrollArea;
class QTimer;
class QToolButton;
class ToggleSwitch;

/**
 * @class RolesSection
 * @brief Role editor over the session's role list.
 */
class RolesSection : public synapsys::ui::SettingsSection {
    Q_OBJECT
public:
    /**
     * @brief Builds the section.
     * @param session The login, whose roles, rank and permissions it reads.
     * @param parent Parent widget.
     */
    explicit RolesSection(synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /** @return Whether the role being edited has changes not yet saved. */
    bool hasUnsavedChanges() const { return dirty_; }

    /**
     * @brief Gives the list the members, so each role shows how many hold it.
     * @param members The accounts; nullptr for no counts. Not owned.
     */
    void setMembers(const AdminUserModel* members);

    /**
     * @brief The server answered a change sent from here.
     * @param success Whether it was applied.
     * @param action Which change.
     * @param roleId The role concerned.
     * @param error The translated reason when refused.
     */
    void onManageResult(bool success, const QString& action, const QString& roleId, const QString& error);

signals:
    /**
     * @brief A change should go to the server.
     * @param body The request as the server reads it.
     */
    void requestRoleManage(const QJsonObject& body);

protected:
    /**
     * @brief Two permissions to a row while the editor is wide enough for them, one otherwise;
     *        and a click on a permission's words ticks its box.
     */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief One permission in the editor: its box, its name and the line on what it allows. */
    struct PermissionEntry {
        quint64 bit = 0;
        QWidget* widget = nullptr;
        QAbstractButton* box = nullptr;
        QLabel* name = nullptr;
        QLabel* hint = nullptr;

        /** @brief Whether it matches what is typed in Find a permission. */
        bool matches = true;
    };

    /** @brief One card of permissions: Server, Channel or Content. */
    struct PermissionGroup {
        synapsys::ui::SettingsCard* card = nullptr;
        QGridLayout* grid = nullptr;
        QVector<PermissionEntry> entries;
    };

    /** @brief The login. */
    synapsys::session::ClientSession* session_;

    /** @brief The accounts the counts are read from; nullptr for none. */
    const AdminUserModel* members_ = nullptr;

    /** @brief How many members hold each role, by id; @everyone's is everyone. */
    QHash<quint64, int> memberCounts_;

    /** @brief Counts once for a burst of roster changes; see setMembers(). */
    QTimer* recountTimer_ = nullptr;

    /** @brief The role being edited, by id; 0 for none. */
    quint64 selectedId_ = 0;

    /** @brief The colour picked for the selected role, as 0xRRGGBB. */
    quint32 color_ = 0;

    /** @brief True while the editor is being filled, so its change signals are ignored. */
    bool filling_ = false;

    /** @brief True once the editor differs from the role as the server has it. */
    bool dirty_ = false;

    /** @brief The list card: New role and New divider, the roles, the order buttons and a note. */
    synapsys::ui::SettingsCard* listCard_ = nullptr;
    QListWidget* list_       = nullptr;
    QToolButton* btnUp_      = nullptr;
    QToolButton* btnDown_    = nullptr;
    QPushButton* btnCreate_  = nullptr;
    QPushButton* btnDivider_ = nullptr;

    /** @brief Find a permission, over the editor. */
    QLineEdit*   search_      = nullptr;
    QLabel*      readOnly_    = nullptr;
    QScrollArea* editorScroll_ = nullptr;

    /** @brief The selected role's name, colour and switches. */
    synapsys::ui::SettingsCard* identityCard_ = nullptr;
    QLabel*      identityTitle_ = nullptr;
    QLineEdit*   name_        = nullptr;
    QLabel*      colorLabel_  = nullptr;
    QPushButton* colorButton_ = nullptr;
    ToggleSwitch* hoist_       = nullptr;
    ToggleSwitch* mentionable_ = nullptr;
    synapsys::ui::SettingsRow* hoistRow_ = nullptr;
    synapsys::ui::SettingsRow* mentionableRow_ = nullptr;

    /** @brief Whether members may pick it in a Roles channel, and why not when it can't be. */
    ToggleSwitch* pickable_ = nullptr;
    synapsys::ui::SettingsRow* pickableRow_ = nullptr;
    QLabel* pickableWhy_ = nullptr;

    /** @brief Each permission's box, by its bit. */
    QHash<quint64, QAbstractButton*> permissionBoxes_;

    /** @brief The permission cards, in order. */
    QVector<PermissionGroup> permissionGroups_;

    /** @brief A permission's name or hint, to the switch a click on it flips. */
    QHash<QObject*, QAbstractButton*> permissionWords_;

    /** @brief Said when Find a permission matches none, with Clear search. */
    synapsys::ui::SettingsCard* noMatchCard_ = nullptr;
    synapsys::ui::SettingsRow* noMatchRow_ = nullptr;

    /** @brief What a divider is, under its name. */
    QLabel*      dividerAbout_   = nullptr;

    /** @brief The card showing how the selected divider heads its roles on a member card. */
    synapsys::ui::SettingsCard* dividerCard_ = nullptr;
    QFrame*      dividerPreview_ = nullptr;

    /** @brief The offer to turn a role that looks like a divider into one. */
    synapsys::ui::SettingsCard* suggestion_ = nullptr;
    QLabel*      suggestionText_ = nullptr;

    /** @brief The Danger zone: Delete role…. */
    synapsys::ui::SettingsCard* dangerCard_ = nullptr;
    synapsys::ui::SettingsRow* deleteRow_ = nullptr;
    QPushButton* btnDelete_  = nullptr;

    /** @brief Discard · Save changes, under the editor while something differs. */
    synapsys::ui::SaveBar* saveBar_ = nullptr;

    /** @brief Builds the list card and its buttons. */
    QWidget* buildListPane();

    /** @brief Builds the editor. */
    QWidget* buildEditorPane();

    /** @brief Builds the identity card: name, colour and the two switches. */
    void buildIdentityCard();

    /**
     * @brief Builds one card of permissions.
     * @param title Its heading.
     * @param note The short note after the heading.
     * @return The group; its entries are added after.
     */
    PermissionGroup buildPermissionGroup(const QString& title, const QString& note);

    /**
     * @brief Builds one permission's entry: the box, its name and its hint under it.
     * @param p The permission.
     * @param parent The card it goes in.
     * @return The entry.
     */
    PermissionEntry buildPermissionEntry(synapsys::model::Permission p, QWidget* parent);

    /** @brief Lays each group's matching permissions out, one under another. */
    void placePermissions();

    /** @brief Shows only the permissions that match Find a permission, and the cards that hold any. */
    void filterPermissions();

    /**
     * @brief Refills the list from the session, keeping the selection.
     *
     * Unsaved edits to a role that is still there are kept in the editor;
     * they go only with the role itself.
     */
    void reload();

    /** @brief Counts again how many members hold each role, and repaints the list. */
    void recountMembers();

    /** @brief Fills the editor with the selected role, or hides it. */
    void showSelected();

    /** @brief Enables what the selected role and the actor's rights allow. */
    void updateControls();

    /** @brief Marks the editor changed when it differs from the role as last saved. */
    void refreshDirty();

    /**
     * @brief The selected role as the server has it.
     * @return The role, or nothing when none is selected.
     */
    std::optional<synapsys::model::RoleDef> selected() const;

    /** @brief The permissions ticked in the editor. */
    quint64 editedPermissions() const;

    /** @brief Shows color_ on the colour button: its swatch and hex code. */
    void paintColorButton();

    /** @brief Sends the editor's contents as an update. */
    void save();

    /**
     * @brief Sends a new role, or a new divider, under the first free default name.
     * @param divider true for a divider.
     */
    void create(bool divider);

    /** @brief Refills the preview of the selected divider. */
    void fillDividerPreview();

    /** @brief Asks, then sends the selected role's turning into a divider. */
    void turnIntoDivider();

    /** @brief Asks, then sends a delete of the selected role. */
    void removeSelected();

    /**
     * @brief Moves the selected role one slot up or down among the ones the actor manages.
     * @param up true to raise it.
     */
    void move(bool up);
};
