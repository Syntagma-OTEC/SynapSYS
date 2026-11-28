/**
 * @file DmNames.cpp
 * @brief Implementation of DmNames.h.
 * @author SashexSRB
 */

#include "DmNames.h"

#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/ui/people/UsersTreeModel.h"

namespace synapsys::controller::dmnames {

QString shown(const QString& peer, const UsersTreeModel* members) {
    const auto& store = network::PlexusPeersStore::instance();
    if (network::peer::isRemote(peer)) return store.personName(peer);
    for (const QString& name : { store.nickname(QString(), peer), members ? members->shownNameOf(peer.toULongLong()) : QString() })
        if (!name.isEmpty()) return name;
    return username(peer, members);
}

QString username(const QString& peer, const UsersTreeModel* members) {
    if (network::peer::isRemote(peer)) return network::PlexusPeersStore::instance().shownName(peer);
    const QString name = members ? members->usernameOf(peer.toULongLong()) : QString();
    return name.isEmpty() ? peer : name;
}

QString onServer(const QString& peer, const UsersTreeModel* members) {
    return network::peer::isRemote(peer) ? network::PlexusPeersStore::instance().onServer(peer) : username(peer, members);
}

}
