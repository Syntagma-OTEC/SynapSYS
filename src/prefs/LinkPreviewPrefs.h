/**
 * @file LinkPreviewPrefs.h
 * @brief Whether this device fetches previews for links it sends.
 * @author SashexSRB
 */

#pragma once

#include <QSettings>

namespace synapsys::utils::LinkPreviewPrefs {

    /** @return Whether links in messages being written get a preview. */
    inline bool enabled() { return QSettings().value("linkPreviews/enabled", true).toBool(); }

    /** @param v Whether links in messages being written get a preview. */
    inline void setEnabled(bool v) { QSettings().setValue("linkPreviews/enabled", v); }
}
