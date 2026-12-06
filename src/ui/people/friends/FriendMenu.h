/**
 * @file FriendMenu.h
 * @brief "Add friend" in every person's menu: messages, the member list, a hub's members, the conversations, the profile card. Hidden for friends, for oneself, and for people on servers that do not understand friend requests.
 * @author SashexSRB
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
        std::function<QString(quint64 userId)> localUsername;                   ///< A member's username here, when a menu knows only the id.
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

    /** @brief Adds "Add friend" for one person when it is offered. @return Whether it was added. */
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
