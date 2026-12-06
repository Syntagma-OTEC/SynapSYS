/**
 * @file FriendMenu.cpp
 * @brief Implementation of FriendMenu.h.
 * @author SashexSRB
 */

#include "FriendMenu.h"

#include "FriendsWords.h"
#include "src/controllers/friends/FriendsController.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/ui/base/Menu.h"

#include <QCoreApplication>
#include <QMenu>

namespace synapsys::ui::friends {

namespace {
    MenuHooks& hooks() {
        static MenuHooks h;
        return h;
    }
}

bool addEntryNow(QMenu& menu, const QString& fp, const QString& userId, const QString& username, const QString& alias);
bool addEntryForPeerNow(QMenu& menu, const QString& peerKey, const QString& username);

void setMenuHooks(const MenuHooks& h) {
    hooks() = h;

    // The menus' inline entries reach this file only while a controller is wired.
    if (h.controller) entryHooks() = { &addEntryNow, &addEntryForPeerNow };
    else entryHooks() = {};
}

namespace {
    /** @return @p username, or for someone here the member list's when it is not known. */
    QString nameFor(const QString& fp, const QString& userId, const QString& username) {
        if (!username.isEmpty() || !fp.isEmpty() || !hooks().localUsername) return username;
        return hooks().localUsername(userId.toULongLong());
    }
}

bool offered(const QString& fp, const QString& userId, const QString& username, const QString& alias) {
    const MenuHooks& h = hooks();
    if (!h.controller || !h.add || userId.isEmpty() || nameFor(fp, userId, username).isEmpty()) return false;

    // Someone elsewhere is addressed as name@alias: no alias, no way to send it.
    if (!fp.isEmpty() && alias.isEmpty()) return false;
    if (h.isSelf && h.isSelf(fp, userId)) return false;
    if (!h.controller->friendsReach(fp)) return false;
    if (h.controller->friendOf(fp, userId).has_value()) return false;

    // Asked already: nothing to send again. Asked by them: Add friend accepts (FriendsUi).
    for (const auto& p : h.controller->pending())
        if (!p.incoming && p.fp == fp && p.userId == userId) return false;
    return true;
}

bool addEntryNow(QMenu& menu, const QString& fp, const QString& userId, const QString& username, const QString& alias) {
    if (!offered(fp, userId, username, alias)) return false;
    const QString who = address(nameFor(fp, userId, username), alias);
    const auto add = hooks().add;
    menu.addAction(menuIcon(u"friends"), QCoreApplication::translate("FriendMenu", "action.addFriend.text"), [add, fp, userId, who] {
        if (add) add(fp, userId, who);
    });
    return true;
}

bool addEntryForPeerNow(QMenu& menu, const QString& peerKey, const QString& username) {
    namespace peer = synapsys::network::peer;
    if (model::ids::isUserId(peerKey)) return addEntryNow(menu, QString(), peerKey, username, QString());
    if (!peer::isRemote(peerKey)) return false;

    // A linked server's person: their server by its tag, their name as it was told.
    const auto& peers = synapsys::network::PlexusPeersStore::instance();
    const auto server = peers.byTag(peer::tagOf(peerKey));
    if (!server) return false;
    const QString name = username.isEmpty() ? peers.nameOf(peerKey) : username;
    return addEntryNow(menu, server->fingerprint, peer::userIdOf(peerKey), name, server->alias);
}

}
