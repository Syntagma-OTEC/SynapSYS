/**
 * @file DmGates.h
 * @brief The policy questions the DM controllers ask other controllers, each with its answer when unwired.
 * @author SashexSRB
 *
 * AppController wires every gate before any frame can arrive (MainWindow calls
 * connectSignals() before the event loop runs). A gate that is still unwired
 * answers with its safe state, and the safe state differs per gate, so each
 * one says its own below. Dropping a wiring line can then never open a gate.
 */
#pragma once

#include <QString>

#include <functional>

namespace synapsys::controller {

    /**
     * @struct DmGates
     * @brief Who is a friend, what the home server closed, and whether only friends may write.
     */
    struct DmGates {
        /** @brief Whether the home server closed the conversation with a peer (DmConversationController::isClosed()). */
        std::function<bool(const QString&)> closed;

        /** @brief Whether a peer is a friend (FriendsController::isFriendPeer()). */
        std::function<bool(const QString&)> isFriend;

        /** @brief Whether "Only friends" holds (FriendsController::onlyFriends()). */
        std::function<bool()> onlyFriends;

        /** @brief Whether a held request is a friend request, shown under Friends (FriendsController::isIncomingPeer()). */
        std::function<bool(const QString&)> isFriendRequest;

        /** @return Whether every gate is wired. */
        bool wired() const { return closed && isFriend && onlyFriends && isFriendRequest; }

        /**
         * @return Whether the conversation with @p peer is closed. Unwired: open, because the home server refuses
         *         what it closed anyway, and a closed answer would park or stop every DM.
         */
        bool closedFor(const QString& peer) const { return closed ? closed(peer) : false; }

        /** @return Whether @p peer is a friend. Unwired: no, so their request waits for the user instead of being accepted. */
        bool friendOf(const QString& peer) const { return isFriend ? isFriend(peer) : false; }

        /**
         * @return Whether only friends may write from linked servers. Unwired: yes, so a stranger's request from a
         *         linked server is dropped rather than let through.
         */
        bool onlyFriendsHolds() const { return onlyFriends ? onlyFriends() : true; }

        /** @return Whether @p peer's held request is a friend request. Unwired: no, so it still shows under Requests. */
        bool friendRequestFrom(const QString& peer) const { return isFriendRequest ? isFriendRequest(peer) : false; }
    };

}
