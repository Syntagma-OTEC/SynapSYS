/**
 * @file CallPeers.h
 * @brief Who is who in a DM call with someone on a linked server (17g-4, protocol 63), and where such a call can live.
 * @author SashexSRB
 *
 * A call lives on one server's LiveKit. People there are "u<id>" (a channel's call) or "u<id>.<device>" (a DM call,
 * one identity per device), and a linked server's person is "r<serverTag>-<userId>.<slot>": their DM store key
 * (PeerRef.h) and a slot of 32 hex digits for the call and device. Hosted by the peer's server, its own people's
 * "u<id>" are that server's people, so they read as remote keys under its tag.
 *
 * The engine and the call views name people by number, as the message models do (peer::numericId()): a userId for
 * someone here, the top bit set for someone on a linked server. These functions turn an identity into that store key
 * and number, strictly: anything not shaped exactly so is nobody (0).
 */

#pragma once

#include "src/network/PeerRef.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <optional>

namespace synapsys::voice {

    /** @brief One TURN server a remote call's media must go through, as the ticket names it. */
    struct RelayServer {
        QString url;          ///< turn:host:port[?transport=udp|tcp] or turns:...
        QString username;     ///< "<expiry>:<callId>".
        QString credential;   ///< base64(HMAC-SHA1(secret, username)).

        bool operator==(const RelayServer& o) const { return url == o.url && username == o.username && credential == o.credential; }
    };

    namespace callpeers {

        /** @brief The most relay addresses a ticket may name; more is not a ticket from a sane server. */
        inline constexpr int kMaxRelayUrls = 8;

        /** @brief Length of a slot or a device id in an identity: 16 bytes as lower-case hex. */
        inline constexpr int kSlotChars = 32;

        /** @return Whether @p s is exactly kSlotChars lower-case hex digits. */
        inline bool isSlot(const QString& s) {
            return s.size() == kSlotChars && network::peer::isTag(s);
        }

        /**
         * @brief The store key behind a LiveKit identity.
         * @param identity "u<id>", "u<id>.<device>" or "r<tag>-<id>.<slot>".
         * @param hostTag The hosting server's tag when it is the peer's (its "u" people are remote then); empty when
         *        this server hosts, or in any call that is not across servers.
         * @param ownTag This server's tag as the host names it, in a hub call hosted elsewhere (17g-6c): this server's
         *        own people come as "r<ownTag>-<id>.<slot>" there and are this server's ids here; empty otherwise.
         * @return Their store key; empty for anything else (a remote identity without its slot is nobody too).
         */
        inline QString keyOfIdentity(const QString& identity, const QString& hostTag = {}, const QString& ownTag = {}) {
            if (identity.isEmpty() || identity.size() > 128) return {};
            const qsizetype dot = identity.indexOf(QLatin1Char('.'));
            const QString who = dot < 0 ? identity : identity.left(dot);
            const QString tail = dot < 0 ? QString() : identity.mid(dot + 1);
            if (dot >= 0 && !isSlot(tail)) return {};

            // Someone of the hosting server.
            if (who.startsWith(QLatin1Char('u'))) {
                const QString id = who.mid(1);
                if (!network::peer::isUserId(id) || id.startsWith(QLatin1Char('0'))) return {};
                if (hostTag.isEmpty()) return id;
                return network::peer::remoteKey(hostTag, id);
            }

            // Someone of a linked server: always with the call's slot.
            if (dot < 0 || !network::peer::isRemote(who)) return {};
            const QString id = network::peer::userIdOf(who);
            if (id.startsWith(QLatin1Char('0'))) return {};
            if (!ownTag.isEmpty() && network::peer::tagOf(who) == ownTag) return id;
            return who;
        }

        /** @return The number the engine and the call views name the person of @p identity by; 0 for nobody. */
        inline quint64 numberOfIdentity(const QString& identity, const QString& hostTag = {}, const QString& ownTag = {}) {
            const QString key = keyOfIdentity(identity, hostTag, ownTag);
            return key.isEmpty() ? 0 : network::peer::numericId(key);
        }

        /** @brief Whose tags a call's identities are read under (keyOfIdentity()). */
        struct IdentityTags {
            QString host;   ///< The hosting server's tag when it is not this one; empty when this server hosts.
            QString own;    ///< This server's tag in a hub call hosted elsewhere; empty otherwise.

            bool operator==(const IdentityTags& o) const { return host == o.host && own == o.own; }
        };

        /** @brief What a server offers for calls with a linked server's people (login profile, PEERS `calls`). */
        struct Flags {
            bool host = false;    ///< It has voice (LiveKit) a call can live on.
            bool relay = false;   ///< It has a TURN relay its members' media can go through.
        };

        /** @brief Where a DM call across servers lives, as the caller decides it. */
        enum class Host { None, Mine, Theirs };

        /**
         * @brief The caller's choice: its own server when it has voice and the peer's server a relay, else the peer's
         *        when it hosts and the own server has a relay, else no call at all.
         * @param own What the caller's server offers (login profile).
         * @param theirs What the peer's server offers to this one (PEERS).
         */
        inline Host chooseHost(Flags own, Flags theirs) {
            if (own.host && theirs.relay) return Host::Mine;
            if (theirs.host && own.relay) return Host::Theirs;
            return Host::None;
        }

        /** @return The ring's word for @p host as the caller sends it: "caller" or "callee"; empty for None. */
        inline QString ringWord(Host host) {
            switch (host) {
                case Host::Mine:   return QStringLiteral("caller");
                case Host::Theirs: return QStringLiteral("callee");
                case Host::None:   break;
            }
            return {};
        }

        /**
         * @brief Whose server hosts a ring's call, from the side that reads it.
         * @param word The ring's host field.
         * @param fromCaller Whether this side made the call.
         * @return Mine or Theirs; None for a word that is neither.
         */
        inline Host hostOfRing(const QString& word, bool fromCaller) {
            if (word == QLatin1String("caller")) return fromCaller ? Host::Mine : Host::Theirs;
            if (word == QLatin1String("callee")) return fromCaller ? Host::Theirs : Host::Mine;
            return Host::None;
        }

        /**
         * @brief Whether a ring from a linked server's person can be answered here, by this server's own flags (17g-4b).
         * @param host Whose server hosts it, from this side (hostOfRing(word, false)).
         * @param own What this server offers (login profile).
         * @return Hosted here: only with voice here. Hosted there: only with a relay here. Never for None.
         */
        inline bool canAnswer(Host host, Flags own) {
            switch (host) {
                case Host::Mine:   return own.host;
                case Host::Theirs: return own.relay;
                case Host::None:   break;
            }
            return false;
        }

        /** @brief How a refused ticket for a call across servers shows (17g-4b), as the local path shows its own. */
        enum class Refusal {
            NoAnswer,     ///< Their side cannot be reached for it: looks like nobody answered.
            Unavailable,  ///< No call with that server's people: "Calls with people on %1 aren't available."
            RelayDown,    ///< "Your server's call relay isn't reachable."
            General       ///< The general line for the error, as for a local call (busy, try later, …).
        };

        /** @return How the ticket error @p error shows. */
        inline Refusal refusalOf(const QString& error) {
            if (error == QLatin1String("PEER_UNREACHABLE") || error == QLatin1String("CALL_UNAVAILABLE")) return Refusal::NoAnswer;
            if (error == QLatin1String("NOT_SUPPORTED") || error == QLatin1String("NOT_LINKED")) return Refusal::Unavailable;
            if (error == QLatin1String("RELAY_UNAVAILABLE")) return Refusal::RelayDown;
            return Refusal::General;
        }

        /** @return Whether @p url is a TURN address as a ticket may name it: turn: or turns:, printable, no spaces, short. */
        inline bool isRelayUrl(const QString& url) {
            if (url.size() < 6 || url.size() > 256) return false;
            if (!url.startsWith(QLatin1String("turn:")) && !url.startsWith(QLatin1String("turns:"))) return false;
            for (const QChar c : url)
                if (c.unicode() <= 0x20 || c.unicode() >= 0x7f) return false;
            return true;
        }

        /**
         * @brief Reads a "there" ticket's relay: {urls:[turn:...], username, credential}.
         * @return One RelayServer per address, the same credentials on each; nothing when anything is off.
         */
        inline std::optional<QList<RelayServer>> parseRelay(const QJsonObject& relay) {
            const QString username = relay.value(QLatin1String("username")).toString();
            const QString credential = relay.value(QLatin1String("credential")).toString();
            const QJsonArray urls = relay.value(QLatin1String("urls")).toArray();
            if (username.isEmpty() || username.size() > 128 || credential.isEmpty() || credential.size() > 128) return std::nullopt;
            if (urls.isEmpty() || urls.size() > kMaxRelayUrls) return std::nullopt;
            for (const QString& s : { username, credential })
                for (const QChar c : s)
                    if (c.unicode() < 0x20 || c.unicode() >= 0x7f) return std::nullopt;

            QList<RelayServer> out;
            for (const QJsonValue& v : urls) {
                const QString url = v.toString();
                if (!isRelayUrl(url)) return std::nullopt;
                out.append({ url, username, credential });
            }
            return out;
        }
    }

}
