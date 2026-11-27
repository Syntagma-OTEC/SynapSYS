/**
 * @file DeviceRemoval.h
 * @brief Whether this device was removed from its account, and what it does with what it holds.
 * @author SashexSRB
 */

#pragma once

#include "src/crypto/DeviceList.h"

#include <QString>
#include <QtGlobal>

#include <optional>

namespace synapsys::controller::devremoval {

    /** @brief What to do about a device the server no longer counts. */
    enum class Verdict {
        NewDevice,   ///< Never on a list here: nothing to erase, it is to be linked.
        NotRemoved,  ///< The verified list still names this device: the server is wrong, nothing happens.
        Erase,       ///< Removed by the account's own key: what it held goes.
        Quarantine   ///< Not confirmed: what it held is moved aside, not deleted.
    };

    /** @brief Decides what a device the server calls unlinked or removed does. @return The verdict. */
    inline Verdict decide(const QString& selfId, std::optional<quint32> lastVersionWithSelf,
                          const std::optional<network::DeviceList>& fresh, bool freshVerifies) {
        // On no list ever: a device new to the account, or one whose old id means nothing now.
        if (!lastVersionWithSelf) return Verdict::NewDevice;

        // Nothing the identity key signed: not enough to delete anything.
        if (!fresh || !freshVerifies) return Verdict::Quarantine;
        if (fresh->contains(selfId)) return Verdict::NotRemoved;

        // An older or the same version without this device would be a list replayed.
        if (fresh->version <= *lastVersionWithSelf) return Verdict::Quarantine;
        return Verdict::Erase;
    }

    /** @brief The version to compare against: the held own list's, when it names this device. */
    inline std::optional<quint32> versionWithSelf(const std::optional<network::DeviceList>& held, const QString& selfId) {
        if (!held || !held->contains(selfId)) return std::nullopt;
        return held->version;
    }
}
