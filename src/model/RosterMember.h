/**
 * @file RosterMember.h
 * @brief One account as the roster lists it, read once where it arrives.
 * @author SashexSRB
 *
 * The roster is every account on the server, and it changes a little at a
 * time: someone connects, goes idle, picks another status line. Each entry
 * is read from its JSON once, here, and kept by id; what follows a change
 * is handed only the members that changed, never the whole list again.
 *
 * Pictures are named by their hash only. The images live in AvatarStore,
 * and whatever shows one asks for it there when it is drawn.
 */

#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace synapsys::model {

    /**
     * @struct RosterMember
     * @brief An account and how it is there, as of the last roster or change.
     */
    struct RosterMember {
        quint64          userId = 0;       ///< The account's id; never 0 for one kept.
        QString          username;         ///< What it is known by.
        QString          displayName;      ///< The name it chose to be shown by; empty for none.
        QString          accountId;        ///< Its user-facing account id; empty when redacted.
        QString          avatarHash;       ///< The hash naming its picture; empty for none.
        QString          bannerHash;       ///< The hash naming its banner; empty for none.
        QString          bio;              ///< Its bio, for the member card.
        QString          customStatus;     ///< The line it shows under its name; empty for none.
        QString          role;             ///< Its highest role's name, as the server put it.
        QString          presence;         ///< "idle", "dnd" or empty, for one connected.
        QVector<quint64> roles;            ///< The roles it holds, by id.
        QDateTime        createdAt;        ///< When it joined.
        qint64           timedOutUntil = 0; ///< Until when it is timed out, in ms since the epoch; 0 when not.
        bool             connected = false; ///< Listed among those connected.
        bool             active = true;    ///< false when banned or deactivated.
        bool             mailboxOn = true; ///< Whether it accepts offline messages.

        /** @brief What it is shown as: its display name, or its username without one. */
        QString shownName() const { return displayName.isEmpty() ? username : displayName; }

        /**
         * @brief Reads one roster entry, already cleaned.
         * @param u The entry.
         * @param isConnected Whether it was listed among those connected.
         * @return The member; userId 0 for an entry without one.
         */
        static RosterMember fromJson(const QJsonObject& u, bool isConnected) {
            RosterMember m;
            m.userId       = u.value(QLatin1String("userId")).toString().toULongLong();
            m.username     = u.value(QLatin1String("username")).toString();
            m.displayName  = u.value(QLatin1String("displayName")).toString();
            m.accountId    = u.value(QLatin1String("accountId")).toString();
            m.avatarHash   = u.value(QLatin1String("avatarHash")).toString();
            m.bannerHash   = u.value(QLatin1String("bannerHash")).toString();
            m.bio          = u.value(QLatin1String("bio")).toString();
            m.customStatus = u.value(QLatin1String("customStatus")).toString();
            m.role         = u.value(QLatin1String("role")).toString();
            m.presence     = isConnected ? u.value(QLatin1String("presence")).toString() : QString();
            m.createdAt    = QDateTime::fromString(u.value(QLatin1String("createdAt")).toString(), Qt::ISODate);
            m.timedOutUntil = u.value(QLatin1String("timedOutUntil")).toString().toLongLong();
            m.connected    = isConnected;
            m.active       = u.value(QLatin1String("isActive")).toBool(true);
            m.mailboxOn    = u.value(QLatin1String("dmMailboxOn")).toBool(true);

            const QJsonArray held = u.value(QLatin1String("roles")).toArray();
            m.roles.reserve(held.size());
            for (const QJsonValue& v : held)
                if (const quint64 id = v.toString().toULongLong(); id != 0) m.roles.append(id);
            return m;
        }

        /** @brief Field by field: an entry that reads the same changes nothing downstream. */
        bool operator==(const RosterMember& o) const {
            return userId == o.userId && connected == o.connected && active == o.active && mailboxOn == o.mailboxOn
                && timedOutUntil == o.timedOutUntil && presence == o.presence && username == o.username
                && displayName == o.displayName && accountId == o.accountId && avatarHash == o.avatarHash
                && bannerHash == o.bannerHash && bio == o.bio && customStatus == o.customStatus && role == o.role
                && roles == o.roles && createdAt == o.createdAt;
        }
        bool operator!=(const RosterMember& o) const { return !(*this == o); }
    };

    /** @brief The whole roster, by user id. */
    using Roster = QHash<quint64, RosterMember>;

}
