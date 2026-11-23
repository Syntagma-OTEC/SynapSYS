/**
 * @file FriendsWords.h
 * @brief What the Friends page, its side panel and its pop-up say about a friend (17h, board FriendsList).
 * @author SashexSRB
 *
 * One place for the words the list and the panel share: a friend's address, the name they are shown by, what the line
 * under it says (presence, status sharing, or what keeps them out of reach), and the error words of a friend request.
 * Every name in them is someone else's text: each is put in with a single .arg() and shown as plain text.
 */

#pragma once

#include "src/controllers/friends/FriendsController.h"
#include "src/ui/base/rows/PresenceAvatar.h"

#include <QString>

namespace synapsys::ui::friends {

    using Friend = synapsys::controller::FriendsController::Friend;
    using Pending = synapsys::controller::FriendsController::Pending;
    using Presence = synapsys::controller::FriendsController::Presence;
    using Reach = synapsys::controller::FriendsController::Reach;

    /** @brief What the app knows about how someone looks, beyond what the controller says (their picture, their display name). */
    struct Look {
        QString picture;       ///< Their picture, base64; empty for their initial.
        QString pictureKey;    ///< What the picture is cached under; empty for their username.
        QString displayName;   ///< Their display name; empty for none.
    };

    /** @return The words of @p key in the Friends page's context. */
    QString text(const char* key);

    /** @return How a person is addressed: "username" here, "username@alias" for a linked server's. */
    QString address(const QString& username, const QString& alias);

    /** @return @p f's address. */
    QString address(const Friend& f);

    /** @return The name a friend is shown by: this account's nickname, else their display name, else their username. */
    QString shownName(const Friend& f, const Look& look);

    /** @return Whether a friend is on this server. */
    inline bool isLocal(const Friend& f) { return f.fp.isEmpty(); }

    /** @return A friend's presence mark: theirs when known (not connected as the grey ring); none for a linked one not sharing it. */
    inline PresenceAvatar::Mark markOf(const Friend& f) {
        switch (f.presence) {
            case Presence::Online:  return PresenceAvatar::Mark::Online;
            case Presence::Away:    return PresenceAvatar::Mark::Idle;
            case Presence::Offline: return PresenceAvatar::Mark::Invisible;
            case Presence::Unknown: break;
        }
        return isLocal(f) ? PresenceAvatar::Mark::Invisible : PresenceAvatar::Mark::None;
    }

    /** @return Whether a friend shows online or away now. */
    inline bool isPresent(const Friend& f) { return f.presence == Presence::Online || f.presence == Presence::Away; }

    /**
     * @return The line under a friend's name: their presence here ("Online", "Idle", "Offline"); for a linked server's
     *         friend, whether they share it ("Away · shares their status with you", "basalt · status not shared"); or
     *         what keeps them out of reach ("kestrel is not linked any more", "quarry changed its key · …", "Account gone").
     */
    QString subLine(const Friend& f);

    /** @return A presence in words, as this server's members show it (@p local: "Idle") or a linked server's ("Away"). */
    QString presenceWord(Presence presence, bool local);

    /** @return What a friend request's error word means, for the Add friend pop-up; @p who is what was typed. */
    QString requestError(const QString& error, const QString& who);

    /** @return Whether @p who reads as something a friend request can go to: a name, name@server, or a contact link. */
    bool readsAsAddress(const QString& who);

    /** @brief Most characters the Add friend field takes (a contact link is the longest). */
    inline constexpr int kAddressMax = 400;

    /** @brief Most characters of a nickname (FriendsController::setNickname). */
    inline constexpr int kNicknameMax = 64;
}
