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

#include <QWidget>
#include <QHash>
#include <QJsonObject>
#include <QVector>

#include "src/model/Role.h"

namespace synapsys::session { class ClientSession; }

class QCheckBox;
class QFormLayout;
class QFrame;
class QGridLayout;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QScrollArea;
class QToolButton;
class QWidget;

/**
 * @class RolesSection
 * @brief Role editor over the session's role list.
 */
class RolesSection : public QWidget {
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
    /** @brief Two permissions to a row while the editor is wide enough for them, one otherwise. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief Lays each group's permissions out, @p columns to a row. */
    void placePermissions(int columns);

    /** @brief The login. */
    synapsys::session::ClientSession* session_;

    /** @brief The role being edited, by id; 0 for none. */
    quint64 selectedId_ = 0;

    /** @brief The colour picked for the selected role, as 0xRRGGBB. */
    quint32 color_ = 0;

    /** @brief True while the editor is being filled, so its change signals are ignored. */
    bool filling_ = false;

    /** @brief True once the editor differs from the role as the server has it. */
    bool dirty_ = false;

    QListWidget* list_       = nullptr;
    QToolButton* btnUp_      = nullptr;
    QToolButton* btnDown_    = nullptr;
    QPushButton* btnCreate_  = nullptr;
    QPushButton* btnDivider_ = nullptr;
    QPushButton* btnDelete_  = nullptr;

    QWidget*     editor_      = nullptr;
    QScrollArea* editorScroll_ = nullptr;
    QLabel*      readOnly_    = nullptr;
    QLineEdit*   name_        = nullptr;
    QPushButton* colorButton_ = nullptr;
    QCheckBox*   hoist_       = nullptr;
    QCheckBox*   mentionable_ = nullptr;
    QFormLayout* form_        = nullptr;
    QHash<quint64, QCheckBox*> permissionBoxes_;
    QVector<QGroupBox*> permissionGroups_;

    /** @brief Each group's grid and its permissions in order; how many to a row; the width two to a row need. */
    QVector<QPair<QGridLayout*, QVector<QCheckBox*>>> permissionGrids_;
    int permissionColumns_ = 0;
    int twoColumnsWidth_ = 0;

    /** @brief What a divider is, over its editor. */
    QLabel*      dividerAbout_   = nullptr;

    /** @brief How the selected divider heads its roles on a card. */
    QFrame*      dividerPreview_ = nullptr;

    /** @brief The offer to turn a role that looks like a divider into one. */
    QFrame*      suggestion_     = nullptr;
    QLabel*      suggestionText_ = nullptr;
    QPushButton* btnSave_     = nullptr;
    QPushButton* btnRevert_   = nullptr;

    /** @brief Builds the list and its buttons. */
    QWidget* buildListPane();

    /** @brief Builds the editor. */
    QWidget* buildEditorPane();

    /**
     * @brief Refills the list from the session, keeping the selection.
     *
     * Unsaved edits to a role that is still there are kept in the editor;
     * they go only with the role itself.
     */
    void reload();

    /** @brief Fills the editor with the selected role, or hides it. */
    void showSelected();

    /** @brief Enables what the selected role and the actor's rights allow. */
    void updateControls();

    /**
     * @brief The selected role as the server has it.
     * @return The role, or nothing when none is selected.
     */
    std::optional<synapsys::model::RoleDef> selected() const;

    /** @brief The permissions ticked in the editor. */
    quint64 editedPermissions() const;

    /** @brief Paints the colour button with color_. */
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
