/**
* @file NotificationPrefs.h
 * @brief What the user wants desktop notifications for, kept per device.
 * @author SashexSRB
 */

#pragma once

#include <QSettings>

namespace synapsys::utils::NotificationPrefs {

    /** @return Whether desktop notifications are shown at all. */
    inline bool enabled() { return QSettings().value("notifications/enabled", true).toBool(); }

    /** @return Whether @everyone and @here notify, where their author could use them. */
    inline bool everyone() { return QSettings().value("notifications/everyone", true).toBool(); }

    /** @return Whether direct messages notify. */
    inline bool directMessages() { return QSettings().value("notifications/directMessages", true).toBool(); }

    /** @return Whether a channel notification shows the message, or only that there is one. */
    inline bool showText() { return QSettings().value("notifications/showText", true).toBool(); }

    /** @param v Whether desktop notifications are shown at all. */
    inline void setEnabled(bool v) { QSettings().setValue("notifications/enabled", v); }

    /** @param v Whether @everyone and @here notify. */
    inline void setEveryone(bool v) { QSettings().setValue("notifications/everyone", v); }

    /** @param v Whether direct messages notify. */
    inline void setDirectMessages(bool v) { QSettings().setValue("notifications/directMessages", v); }

    /** @param v Whether a channel notification shows the message. */
    inline void setShowText(bool v) { QSettings().setValue("notifications/showText", v); }
}
