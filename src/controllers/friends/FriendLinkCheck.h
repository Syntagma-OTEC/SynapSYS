/**
 * @file FriendLinkCheck.h
 * @brief A friend request from a contact link (17h): the keys found are compared with the link before anything is pinned.
 * @author SashexSRB
 */

#pragma once

#include "src/network/ContactLink.h"

#include <QByteArray>

namespace synapsys::controller::friends {

    /**
     * @return Whether identity keys are the ones a contact link pins (its identity fingerprint). An empty or malformed
     *         pin matches nothing. Asked before trustPeerIdentity() pins them: on a mismatch nothing is pinned or set up.
     */
    inline bool linkKeysMatch(const QByteArray& pin, const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
        if (pin.isEmpty()) return false;
        network::ContactLink link;
        link.identityFp = pin;
        return network::contact::identityMatches(link, dhPublicKey, signPublicKey);
    }

}
