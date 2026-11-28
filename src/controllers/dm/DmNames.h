/**
 * @file DmNames.h
 * @brief How a direct-message peer is named: shown by nickname, display name or username; known by username.
 * @author SashexSRB
 */

#pragma once

#include <QString>

class UsersTreeModel;

namespace synapsys::controller::dmnames {

    /** @return How @p peer is shown: nickname, else display name, else username, never a server; their id while unknown. */
    QString shown(const QString& peer, const UsersTreeModel* members);

    /** @return The name nobody else wears: a username here, name@alias for a linked server's person; their id while unknown. */
    QString username(const QString& peer, const UsersTreeModel* members);

    /** @return For texts about safety and keys: shown() and a linked person's server ("Juno on kestrel"), else username(). */
    QString onServer(const QString& peer, const UsersTreeModel* members);

}
