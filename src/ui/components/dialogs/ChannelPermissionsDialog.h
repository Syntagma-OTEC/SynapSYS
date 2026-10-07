/**
 * @file ChannelPermissionsDialog.h
 * @brief Per-role overwrites for one channel or category.
 * @author SashexSRB
 *
 * Each role gets a row of three-way switches, one per channel permission:
 * allow, inherit or deny. Roles the actor
 * cannot manage are shown as they are; bits the actor does not hold cannot
 * be allowed.
 */

#pragma once

#include <QDialog>
#include <QHash>
#include <QVector>

#include "src/model/Role.h"

namespace synapsys::session { class ClientSession; }

class QButtonGroup;
class QListWidget;
class QWidget;

/**
 * @class ChannelPermissionsDialog
 * @brief Edits the overwrites of one target and reports what changed.
 */
class ChannelPermissionsDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @struct Change
     * @brief One overwrite as it should be after the dialog.
     */
    struct Change {
        quint64 roleId = 0;   ///< The role.
        bool    cleared = false; ///< true to remove the overwrite; allow and deny are then unused.
        quint64 allow = 0;    ///< Bits allowed.
        quint64 deny = 0;     ///< Bits denied.
    };

    /**
     * @brief Builds the dialog.
     * @param session The login, whose roles and rights it reads.
     * @param targetName What is being edited, for the title.
     * @param current The overwrites as the server has them.
     * @param shown The permissions offered: what the channel's kind has; every one for a category.
     *        Overwrites of any others stay as they are.
     * @param parent Parent widget.
     */
    ChannelPermissionsDialog(synapsys::session::ClientSession* session, const QString& targetName,
                             const QVector<synapsys::model::Overwrite>& current,
                             quint64 shown = synapsys::model::kChannelPermissions, QWidget* parent = nullptr);

    /**
     * @brief What differs from the overwrites given at construction, after accept.
     * @return One entry per role whose overwrite changed.
     */
    QVector<Change> changes() const;

private:
    /** @brief The three states of one switch. */
    enum State { Deny = 0, Inherit = 1, Allow = 2 };

    /** @brief The login. */
    synapsys::session::ClientSession* session_;

    /** @brief The permissions offered here. */
    quint64 shown_ = 0;

    /** @brief The overwrites as they came in, by role. */
    QHash<quint64, synapsys::model::Overwrite> original_;

    /** @brief The switch groups, by role then by permission bit. */
    QHash<quint64, QHash<quint64, QButtonGroup*>> switches_;

    /** @brief The role list, highest first. */
    QListWidget* list_ = nullptr;

    /** @brief One editor page per role, by role id. */
    QHash<quint64, QWidget*> pages_;

    /**
     * @brief Builds the switches for one role.
     * @param role The role.
     * @return The page.
     */
    QWidget* buildPage(const synapsys::model::RoleDef& role);

    /**
     * @brief What the switches say for one role.
     * @param roleId The role.
     * @param allow Receives the allowed bits.
     * @param deny Receives the denied bits.
     */
    void read(quint64 roleId, quint64& allow, quint64& deny) const;
};
