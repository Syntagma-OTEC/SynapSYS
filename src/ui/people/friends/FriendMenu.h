/**
 * @file FriendMenu.h
 * @brief "Add friend" in every person's menu (17h): messages, the member list, a hub's members, the conversations, the
 *        profile card. Hidden for friends, for oneself, and for people on servers that do not understand friend requests.
 * @author SashexSRB
 *
 * The menus are made by several controllers; each asks here. FriendsUi registers the controller and what a click does
 * once it is wired; until then (and after the login ends) no entry is added anywhere. addEntry() and addEntryForPeer()
 * are inline and forward to what setMenuHooks() installed, so a menu's code links without the friends code (the small
 * test programs that build a member card alone).
 */

#pragma once

#include <QPointer>
#include <QString>

#include <functional>

#include <QMenu>

namespace synapsys::controller { class FriendsController; }

namespace synapsys::ui::friends {

    /** @brief What the menus need: the controller, who this account is, and what Add friend does. */
    struct MenuHooks {
        QPointer<synapsys::controller::FriendsController> controller;
        std::function<bool(const QString& fp, const QString& userId)> isSelf;   ///< Whether that is this account.
        std::function<void(const QString& fp, const QString& userId, const QString& who)> add;   ///< Add friend clicked (who: name or name@alias).
        std::function<QString(const QString& userId)> localUsername;            ///< A member's username here, when a menu knows only the id.
    };

    /** @brief Sets the hooks (FriendsUi); an empty set takes the entries out of every menu. */
    void setMenuHooks(const MenuHooks& hooks);

    /** @brief What setMenuHooks() installs for the inline entries below; empty until FriendsUi is wired. */
    struct EntryHooks {
        std::function<bool(QMenu&, const QString&, const QString&, const QString&, const QString&)> person;
        std::function<bool(QMenu&, const QString&, const QString&)> peer;
    };

    /** @return The installed entries (one per program). */
    inline EntryHooks& entryHooks() {
        static EntryHooks hooks;
        return hooks;
    }

    /**
     * @brief Adds "Add friend" for one person when it is offered.
     * @param menu The person's menu.
     * @param fp Their server's fingerprint; empty for this server.
     * @param userId Their account's id there.
     * @param username Their username there; for someone here it may be empty (the member list's is taken).
     * @param alias Their server's alias here; empty for this server (and needed for anyone else's).
     * @return Whether it was added.
     */
    inline bool addEntry(QMenu& menu, const QString& fp, const QString& userId, const QString& username, const QString& alias) {
        return entryHooks().person ? entryHooks().person(menu, fp, userId, username, alias) : false;
    }

    /**
     * @brief The same for someone known by their conversation's key: a userId here, or a linked server's person's key
     *        (the alias and fingerprint come from the linked servers).
     * @param username Their username, when the caller knows it; else taken from what the linked servers said.
     */
    inline bool addEntryForPeer(QMenu& menu, const QString& peerKey, const QString& username) {
        return entryHooks().peer ? entryHooks().peer(menu, peerKey, username) : false;
    }

    /** @return Whether "Add friend" would be offered for that person (the UI harness, and the profile card's button). */
    bool offered(const QString& fp, const QString& userId, const QString& username, const QString& alias);
}
