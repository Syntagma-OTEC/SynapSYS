/**
 * @file AppPaths.h
 * @brief The one directory every local store lives in.
 * @author SashexSRB
 *
 * Everything the client keeps on disk (the DM vault and the stores sealed
 * under it, pinned server identities, saved servers, user themes, cached
 * avatars) belongs in the same place, and that place is the *local*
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
     * @return Absolute path to the local application data directory.
     */
    QString appDataDir();

    /**
     * @brief Where the pictures and files of personal notes are kept, sealed, one folder for the device.
     *
     * Each is sealed under its own key, and the key is in its note, sealed with the notebook.
     */
    QString noteFilesDir();

    /**
     * @brief Creates a directory only its owner may read, write or enter, and tightens one that exists.
     *
     * What the client keeps (keys, servers it trusts, other people's avatars
     * and images) is nobody else's business on a shared machine. The mode is
     * set on the directory itself, not on parents it had to create.
     *
     * @param path The directory.
     * @return true if it exists afterwards.
     */
    bool makePrivateDir(const QString& path);

    /**
     * @brief Gives a file read and write for its owner only.
     * @param path The file, which has to exist.
     */
    void makePrivateFile(const QString& path);

}
