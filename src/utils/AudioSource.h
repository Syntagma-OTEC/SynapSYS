/**
 * @file AudioSource.h
 * @brief A received sound as the player is given it: checked, and with its tags cut off.
 * @author SashexSRB
 */

#pragma once

#include <QString>

class QIODevice;
class QObject;

namespace synapsys::utils::AudioSource {

    /** @brief What the player is handed. */
    struct Opened {
        QIODevice* device = nullptr;   ///< The sound alone; owned by the parent given.
        QString    hint;               ///< The name to tell the backend, chosen from the bytes.
    };

    /**
     * @brief Checks a sound and shows the player only the sound in it.
     * @param reader The plain file, open for reading; it must outlive what is returned.
     * @param parent Owner of the device returned.
     * @return The device and its hint, or an empty device if the file is not a sound played here.
     */
    Opened open(QIODevice* reader, QObject* parent);

}
