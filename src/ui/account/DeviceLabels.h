/**
 * @file DeviceLabels.h
 * @brief How the account's devices are named on screen: a platform's name, and a device without a name (17d).
 * @author SashexSRB
 *
 * A device's name is the user's own, kept on their devices only, and may be
 * empty; it is then shown by what it runs on. Names come cleaned
 * (DeviceIdentity::cleanName), and are cleaned again here, since another of
 * the account's devices sent them: whatever shows them still does so as
 * plain text.
 */

#pragma once

#include <QString>

namespace synapsys::ui {

    /**
     * @param platform "linux", "windows", "macos", "other", or empty.
     * @return Its name on screen: Linux, Windows, macOS, or a word for any other.
     */
    QString platformLabel(const QString& platform);

    /**
     * @param name The device's name; may be empty.
     * @param platform What it runs on; may be empty.
     * @return The name, cleaned; for none, "Linux device" and the like.
     */
    QString deviceLabel(const QString& name, const QString& platform);

}
