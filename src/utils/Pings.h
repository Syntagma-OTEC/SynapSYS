/**
 * @file Pings.h
 * @brief What a channel message is to the logged-in account: a mention, a reply, a role's or everyone's ping.
 * @author SashexSRB
 *
 * Shared by the desktop notifications, the sounds and the inbox, so each
 * calls the same message the same thing.
 */

#pragma once

#include "src/model/Message.h"
#include "src/utils/MessageMarkup.h"

#include <QString>
#include <QVector>

namespace synapsys::utils {

    /** @brief How a message pings the account, the first that holds in this order. */
    enum class Ping { None, Reply, Mention, Role, Everyone };

    /** @brief A ping, and the role for Ping::Role. */
    struct PingOf {
        Ping    kind = Ping::None;
        quint64 roleId = 0;
    };

    /**
     * @brief How a message pings @p me.
     * @param plaintext Its words, opened: a post's body, a media item's title, a message's text.
     * @param message The message as the server stamped it: which roles it was let ping, and whether everyone.
     * @param me The account.
     * @param myRoles Its roles.
     */
    inline PingOf pingOf(const QString& plaintext, const model::Message& message, quint64 me, const QVector<quint64>& myRoles) {
        // A forward pings nobody: its mentions were someone else's. Only one the server stamped as a forward,
        // though: words that merely begin like one ping as any message does.
        if (me == 0 || (MessageMarkup::isForward(plaintext) && !message.forward().isEmpty())) return {};
        const QString body = MessageMarkup::body(plaintext);
        if (MessageMarkup::replyPing(plaintext) == me)          return { Ping::Reply, 0 };
        if (MessageMarkup::mentionedUsers(body).contains(me))   return { Ping::Mention, 0 };

        // A role of ours, where the server let the author ping it.
        const QVector<quint64> stamped = message.mentionRoles();
        for (quint64 role : MessageMarkup::mentionedRoles(body))
            if (stamped.contains(role) && myRoles.contains(role)) return { Ping::Role, role };

        // The server stamped whether the author could ping everyone; from anyone
        // who could not, @everyone and @here are just words.
        if (message.mentionEveryone() && (MessageMarkup::mentionsEveryone(body) || MessageMarkup::mentionsHere(body)))
            return { Ping::Everyone, 0 };
        return {};
    }

}
