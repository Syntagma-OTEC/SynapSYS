/**
 * @file DeviceLabels.h
 * @brief How the account's devices are named on screen: a platform's name, and a device without a name.
 * @author SashexSRB
 */

#pragma once

#include <QString>

namespace synapsys::ui {

    /** @brief @p platform: "linux", "windows", "macos", "other", or empty. */
    QString platformLabel(const QString& platform);

    /** @brief @p name: The device's name; may be empty. @p platform: What it runs on; may be empty. */
    QString deviceLabel(const QString& name, const QString& platform);

}
