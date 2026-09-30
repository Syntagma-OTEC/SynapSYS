/**
 * @file RevealInFolder.h
 * @brief Shows a saved file in the system's file manager, without opening it.
 * @author SashexSRB
 *
 * A received file is never opened by this application: whatever it is, an
 * executable, a script or a document with macros, the user decides what to
 * do with it from their file manager. So this selects the file in its folder
 * where the platform can (Explorer, Finder, the freedesktop FileManager1
 * interface), and otherwise opens only the folder.
 */

#pragma once

#include <QString>

namespace synapsys::utils {

    /**
     * @brief Shows a file in its folder.
     * @param path The file.
     */
    void revealInFolder(const QString& path);

}
