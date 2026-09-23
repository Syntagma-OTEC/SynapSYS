/**
* @file AppPaths.h
 * @brief The one directory every local store lives in.
 * @author SashexSRB
 *
 * Everything the client keeps on disk - the DM vault and the stores sealed
 * under it, pinned server identities, saved servers, user themes, cached
 * avatars - belongs in the same place, and that place is the *local*
 * application data directory.
 *
 * The distinction only exists on Windows, where QStandardPaths::AppDataLocation
 * is the roaming profile: on a domain account it is copied to a file server at
 * every logon and logoff. The vault holds the master key that seals the DM
 * identity private keys, so roaming it would push a user's long-term private
 * keys onto infrastructure they do not control, silently, as a side effect of
 * signing in at work. AppLocalDataLocation stays on the machine.
 *
 * On Linux and macOS the two resolve to the same directory, so this changes
 * nothing there.
 */

#pragma once

#include <QString>

namespace synapsys::utils {

    /**
     * @brief The directory to put local data in, created if absent.
     *
     * On first call, moves anything left behind in the old roaming directory -
     * see AppPaths.cpp for why that is done entry by entry rather than by
     * moving the directory whole.
     */
    QString appDataDir();

}
