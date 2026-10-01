/**
 * @file PermissionNames.h
 * @brief What each permission is called, and what it allows, as the user reads it.
 * @author SashexSRB
 *
 * Shared by the role editor, which lists them, and the audit log, which says
 * which were given and taken.
 */

#pragma once

#include "src/model/Role.h"

#include <QString>

namespace synapsys::ui {

    /**
     * @brief A permission's name, translated.
     * @param p The permission.
     * @return Its name, as in the role editor.
     */
    QString permissionLabel(synapsys::model::Permission p);

    /**
     * @brief What a permission lets its holder do, translated.
     * @param p The permission.
     * @return One sentence.
     */
    QString permissionHint(synapsys::model::Permission p);

    /**
     * @brief The permissions in a set, by name.
     * @param bits The set.
     * @return Their names, comma separated, in the role editor's order; empty for none.
     */
    QString permissionList(quint64 bits);

}
