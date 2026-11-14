/**
 * @file PlexusUi.h
 * @brief The decisions behind the cross-server DM screens (17g-2b), kept apart from the widgets so they can be tested.
 *
 * What the New message dialog makes of its To field, what a lookup's answer opens (the same for a name found and a
 * name not found), which state line a send to a linked server's person shows, what a conversation's row says under
 * its name, and the rows of the Requests view.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/dm/DmWire.h"
#include "src/network/FirstContactStore.h"
#include "src/network/PeerRef.h"
#include "src/utils/UsernamePolicy.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <functional>
#include <optional>

namespace synapsys::controller::plexusui {

    // --- New message: the To field ---------------------------------------------------------

    /**
     * @struct To
     * @brief What the To field holds, as the dialog reads it.
     */
    struct To {
        enum class Kind {
            Empty,        ///< Nothing typed.
            Local,        ///< A name on this server.
            Remote,       ///< name@alias of a linked server.
            ContactLink,  ///< A pasted contact link: the 17b link path checks it.
            NotLinked,    ///< name@alias of a server this one does not link with.
            Invalid,      ///< Anything else.
        };
        Kind kind = Kind::Empty;
        QString name;    ///< The username (Local, Remote, NotLinked).
        QString alias;   ///< The server's alias, in lower case (Remote, NotLinked).
    };

    /**
     * @brief Reads the To field.
     * @param typed What is in it.
     * @param linkedAliases The aliases of the servers this one links with now.
     * @param linkedKnown Whether the linked servers were fetched at all; before that an alias is taken as linked
     *        (the lookup says otherwise, after waiting for them).
     */
    inline To readTo(const QString& typed, const QStringList& linkedAliases, bool linkedKnown) {
        const QString text = typed.trimmed();
        if (text.isEmpty()) return {};
        if (text.startsWith(QLatin1String("synapsys:"), Qt::CaseInsensitive)) return { To::Kind::ContactLink, {}, {} };

        // One leading '@' is how a name is mentioned: the name it mentions.
        const int at = text.indexOf(QLatin1Char('@'));
        if (at == 0 && text.count(QLatin1Char('@')) == 1) {
            const QString name = text.mid(1);
            return utils::isValidUsername(name) ? To{ To::Kind::Local, name, {} } : To{ To::Kind::Invalid, {}, {} };
        }
        if (at > 0) {
            const std::optional<network::peer::Address> address = network::peer::parseAddress(text);
            if (!address) return { To::Kind::Invalid, {}, {} };
            const bool linked = !linkedKnown || linkedAliases.contains(address->alias);
            return { linked ? To::Kind::Remote : To::Kind::NotLinked, address->name, address->alias };
        }
        return utils::isValidUsername(text) ? To{ To::Kind::Local, text, {} } : To{ To::Kind::Invalid, {}, {} };
    }

    // --- What a lookup opens ----------------------------------------------------------------

    /** @brief What the client does with a lookup's answer. */
    enum class Opens {
        PendingConversation,  ///< The conversation, waiting for its first message: the same for found and not found.
        NotLinkedNotice,      ///< "<server> isn't linked with a server called <alias>."
        FailedNotice,         ///< The lookup could not be made (unreachable, not supported, rate limited, forked, other).
    };

    /**
     * @return What @p status leads to. Found and NotFound open the same pending conversation: for one not found the
     *         first message stays on this device as "Request sent", so the client never shows whether a name exists.
     */
    inline Opens afterLookup(dmwire::Lookup::Status status) {
        switch (status) {
            case dmwire::Lookup::Status::Found:
            case dmwire::Lookup::Status::NotFound:  return Opens::PendingConversation;
            case dmwire::Lookup::Status::NotLinked: return Opens::NotLinkedNotice;
            default:                                return Opens::FailedNotice;
        }
    }

    // --- A send's state line ------------------------------------------------------------------

    /** @brief The line under a message to a linked server's person. */
    enum class SendLine {
        None,      ///< The normal look: delivered, or queued while the link is up.
        Waiting,   ///< "Waiting for <alias> · sends when it is back (up to 7 days)": queued while the link is down.
        NotSent,   ///< "Not sent" with Retry: refused or expired.
    };

    /** @return The line a send in @p state shows while its server's link is @p linkUp. */
    inline SendLine sendLine(dmwire::SendState state, bool linkUp) {
        switch (state) {
            case dmwire::SendState::Queued:  return linkUp ? SendLine::None : SendLine::Waiting;
            case dmwire::SendState::Expired:
            case dmwire::SendState::Refused: return SendLine::NotSent;
            case dmwire::SendState::None:
            case dmwire::SendState::Delivered: return SendLine::None;
        }
        return SendLine::None;
    }

    // --- An address nobody was found at: its first message over time ---------------------------

    /** @brief How long a linked server's queue holds a send while its link is down, as the client knows it (7 days). */
    inline constexpr qint64 kQueueLifeMs = 7LL * 24 * 3600 * 1000;

    /**
     * @brief Where the kept first message to an address nobody was found at stands now (17g-2b): the lifecycle a found
     *        one's request has, taken only from the link's state and the clock, never from anything a server says.
     *
     * Queued becomes Delivered once its server's link is up (at once, or at the next PEERS that says so), Expired after
     * kQueueLifeMs with the link down all along; anything else stays. A found request goes the same way: its server
     * holds it (done → delivered) as soon as the link carries it, and the queue drops it after the same time.
     */
    inline dmwire::SendState unansweredState(dmwire::SendState state, bool linkUp, qint64 sentMs, qint64 nowMs) {
        if (state != dmwire::SendState::Queued) return state;
        if (linkUp) return dmwire::SendState::Delivered;
        if (nowMs - sentMs >= kQueueLifeMs) return dmwire::SendState::Expired;
        return dmwire::SendState::Queued;
    }

    // --- Another device of one's own: its outstanding request -----------------------------------

    /** @brief What a "peer-pending:" marker from another device of one's own does here (17g-2b). */
    enum class Elsewhere {
        Ignore,  ///< Nothing changes: this device's own request, one held already, a conversation already under way, or an
                 ///< "off" for an address nobody was found at (those never stop being requests).
        Hold,    ///< Kept as the sending device keeps it: the conversation, its request marked sent ("Request sent").
        Clear,   ///< Over: no request outstanding here either.
    };

    /**
     * @param pending The marker says the request went (on) or is over (off).
     * @param unanswered It names an address nobody was found at.
     * @param heldHere A request to them is outstanding here already (this device's own, or held before).
     * @param underWay This device has sessions with their devices (the conversation was accepted here already).
     */
    inline Elsewhere pendingElsewhere(bool pending, bool unanswered, bool heldHere, bool underWay) {
        if (!pending) return unanswered ? Elsewhere::Ignore : Elsewhere::Clear;
        if (heldHere || underWay) return Elsewhere::Ignore;
        return Elsewhere::Hold;
    }

    // --- A conversation's row in the Messages list -------------------------------------------

    /** @brief What a linked server's person's row says under the name. */
    struct RowLine {
        enum class Kind {
            Usual,        ///< What a row says anyway (a call, a status).
            Waiting,      ///< "Waiting for <alias> · N", in the warning color.
            RequestSent,  ///< "Request sent": the first message went (or, for nobody found, stays here).
        };
        Kind kind = Kind::Usual;
        int count = 0;   ///< Waiting: how many sends wait.
    };

    /**
     * @param queued How many sends to them are queued now.
     * @param linkUp Whether their server's link is up.
     * @param requestSent Whether a request with its first message is out and not answered yet.
     */
    inline RowLine rowLine(int queued, bool linkUp, bool requestSent) {
        if (queued > 0 && !linkUp) return { RowLine::Kind::Waiting, queued };
        if (requestSent) return { RowLine::Kind::RequestSent, 0 };
        return {};
    }

    // --- The Requests view ----------------------------------------------------------------------

    /**
     * @struct RequestRow
     * @brief One card of the Requests view: a request held here, from this server or a linked one.
     */
    struct RequestRow {
        enum class Body {
            Text,          ///< The first message's preview (a linked server's request).
            Opening,       ///< A linked server's request whose preview is not opened yet.
            TooLarge,      ///< A first message too large to keep.
            AcceptFailed,  ///< Accept failed; it can be tried again.
            VerifyFirst,   ///< A request from this server, held until verified (17b): no message rides in it.
        };
        QString peer;          ///< Store key.
        bool remote = false;
        QString name;          ///< Their username, or "#<userId>" while it is not known.
        QString address;       ///< name@alias for a linked server's person; the name for one here.
        QString alias;         ///< Their server's alias here; empty for one here.
        QString pictureHash;   ///< A linked server's person's picture hash (17g-3); empty for none.
        QString preview;       ///< Body Text: the sanitized preview.
        qint64 receivedMs = 0;
        Body body = Body::Text;
    };

    /**
     * @brief The Requests view's cards, newest first.
     * @param peers Who has a request held (the conversation list's held rows).
     * @param heldOf What is held from someone.
     * @param nameOf Someone's username ("" while not known); for one here, as the members list shows them.
     * @param aliasOf A remote person's server's alias here ("" when gone).
     * @param acceptFailed Whether accepting someone's request failed.
     */
    inline QList<RequestRow> requestRows(const QStringList& peers,
                                         const std::function<std::optional<network::FirstContactStore::HeldRequest>(const QString&)>& heldOf,
                                         const std::function<QString(const QString&)>& nameOf,
                                         const std::function<QString(const QString&)>& aliasOf,
                                         const std::function<bool(const QString&)>& acceptFailed) {
        QList<RequestRow> rows;
        for (const QString& peer : peers) {
            const auto held = heldOf(peer);
            if (!held) continue;

            RequestRow r;
            r.peer = peer;
            r.remote = network::peer::isRemote(peer);
            r.receivedMs = held->receivedMs;
            const QString name = nameOf(peer);
            r.name = name.isEmpty() ? QLatin1Char('#') + network::peer::userIdOf(peer) : name;
            if (r.remote) {
                r.alias = aliasOf(peer);
                r.address = network::peer::shown(name, network::peer::userIdOf(peer), r.alias);
                r.preview = held->preview.simplified();
                r.body = acceptFailed(peer) ? RequestRow::Body::AcceptFailed
                       : held->firstTooLarge ? RequestRow::Body::TooLarge
                       : r.preview.isEmpty() ? RequestRow::Body::Opening : RequestRow::Body::Text;
            } else {
                r.address = r.name;
                r.body = RequestRow::Body::VerifyFirst;
            }
            rows.append(r);
        }
        std::stable_sort(rows.begin(), rows.end(), [](const RequestRow& a, const RequestRow& b) { return a.receivedMs > b.receivedMs; });
        return rows;
    }

    /** @brief How long ago a request came, as its card says it. */
    struct Age {
        enum class Unit { JustNow, Minutes, Hours, Days };
        Unit unit = Unit::JustNow;
        qint64 count = 0;
    };

    /** @return The age of something received at @p thenMs, seen at @p nowMs (a clock set back reads "just now"). */
    inline Age ageOf(qint64 thenMs, qint64 nowMs) {
        const qint64 minutes = (nowMs - thenMs) / 60000;
        if (minutes < 1) return {};
        if (minutes < 60) return { Age::Unit::Minutes, minutes };
        if (minutes < 24 * 60) return { Age::Unit::Hours, minutes / 60 };
        return { Age::Unit::Days, minutes / (24 * 60) };
    }
}
