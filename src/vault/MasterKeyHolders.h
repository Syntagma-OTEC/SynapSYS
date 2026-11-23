/**
 * @file MasterKeyHolders.h
 * @brief The one list of stores that keep a copy of the DM master key.
 * @author SashexSRB
 *
 * A store that holds the key in memory must get the new one when the key
 * rotates, or it keeps sealing under the old key until it closes. Keeping
 * the list here means the rotation and its test walk the same stores.
 */
#pragma once

#include <QByteArray>

namespace synapsys::network::masterkeys {

    /** @brief Moves every store that holds a copy of the master key from @p oldKey to @p newKey. */
    void replace(const QByteArray& oldKey, const QByteArray& newKey);

}
