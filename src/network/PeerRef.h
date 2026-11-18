/**
 * @file PeerRef.h
 * @brief Who a direct message is with: a person on this server, or one on a linked server (Plexus, 17g-2).
 * @author SashexSRB
 *
 * A person is (their server's identity key, their userId), as 17f binds it
 * into every DM. Everything above the wire names a person by one string, the
 * store key: the userId alone for someone on this server, exactly as before,
 * and "r<serverTag>-<userId>" for someone on a linked server, where serverTag
 * is LocalVault::serverTag() of that server's key (32 lower-case hex digits).
 * The two forms never collide (a userId is digits only), a remote key starts
 * with a letter and holds no '_' or '.', so it is safe in file names, sync
 * keys and model roles alike.
 *
 * Crypto never sees a store key: addressOf() / userIdOf() give back the
 * userId and the server key every signature and proof is checked under.
 */

#pragma once

#include <QByteArray>
#include <QChar>
#include <QString>

#include <optional>

#include "src/model/Ids.h"
#include "src/shared/UsernamePolicy.h"

namespace synapsys::network {

    /**
     * @struct PeerRef
     * @brief A person a DM can be with.
     */
    struct PeerRef {
        QByteArray serverKey;   ///< Their server's identity key; empty for this server.
        QString userId;         ///< Their userId on that server (decimal).
        QString alias;          ///< What this server's operator calls that server; display only.

        /** @return Whether they are on another server. */
        bool remote() const { return !serverKey.isEmpty(); }

        /** @return Their store key (peer::keyOf()); empty when the userId or the server key is off. */
        QString key(const QByteArray& homeKey) const;
    };

    namespace peer {

        /** @brief Length of a server tag: 16 bytes as lower-case hex. */
        inline constexpr int kTagChars = 32;



        /** @return Whether @p key is the store key of someone on a linked server: "r<tag>-<userId>". */
        inline bool isRemote(const QString& key) {
            return key.size() > 2 + kTagChars && key.at(0) == QLatin1Char('r') && key.at(1 + kTagChars) == QLatin1Char('-')
                && model::ids::isTag(key.mid(1, kTagChars)) && model::ids::isUserId(key.mid(2 + kTagChars));
        }

        /** @return Whether @p key names a person: a userId on this server, or a remote key. */
        inline bool isKey(const QString& key) {
            return model::ids::isUserId(key) || isRemote(key);
        }

        /** @return The store key of someone on the server tagged @p tag; empty when either part is off. */
        inline QString remoteKey(const QString& tag, const QString& userId) {
            if (!model::ids::isTag(tag) || !model::ids::isUserId(userId)) return {};
            return QLatin1Char('r') + tag + QLatin1Char('-') + userId;
        }

        /** @return The server tag of a remote key; empty for a local one. */
        inline QString tagOf(const QString& key) {
            return isRemote(key) ? key.mid(1, kTagChars) : QString();
        }

        /** @return The userId inside a store key (the key itself for a local one); empty when it is not a key. */
        inline QString userIdOf(const QString& key) {
            if (model::ids::isUserId(key)) return key;
            return isRemote(key) ? key.mid(2 + kTagChars) : QString();
        }

        /**
         * @brief The server tag of an identity key, as LocalVault::serverTag() makes it.
         *
         * Kept here too so the pure code and its tests need no vault: BLAKE2b-128 over
         * "synapsys-vault-server-v1\0" || key, lower-case hex.
         */
        QString tagOfServerKey(const QByteArray& serverKey);

        /**
         * @brief The store key of @p ref.
         * @param ref The person.
         * @param homeKey This server's identity key: someone on it is local whatever @p ref says.
         * @return Their key; empty when the userId or the server key is off.
         */
        inline QString keyOf(const PeerRef& ref, const QByteArray& homeKey) {
            if (!ref.remote() || ref.serverKey == homeKey) return model::ids::isUserId(ref.userId) ? ref.userId : QString();
            return remoteKey(tagOfServerKey(ref.serverKey), ref.userId);
        }

        /** @return The 64 lower-case hex digits of a server's fingerprint (BLAKE2b-256 of its key), as the wire names it. */
        QString fingerprintOf(const QByteArray& serverKey);

        /**
         * @return A fingerprint as the server wrote it (any case, groups apart by colons, spaces or dashes, or
         *         none) as 64 lower-case hex digits; empty when it is not one whole fingerprint.
         */
        inline QString normalFingerprint(const QString& text) {
            if (text.size() > 96) return {};
            QString hex;
            hex.reserve(64);
            for (const QChar c : text) {
                if (c == QLatin1Char(':') || c == QLatin1Char(' ') || c == QLatin1Char('-')) continue;
                const char16_t u = c.unicode();
                const bool digit = u >= u'0' && u <= u'9';
                const bool letter = (u >= u'a' && u <= u'f') || (u >= u'A' && u <= u'F');
                if (!digit && !letter) return {};
                hex.append(c.toLower());
            }
            return hex.size() == 64 ? hex : QString();
        }

        /** @return Whether @p alias is one an operator could have given: 1..32 of a-z, 0-9, '-', a letter first. */
        inline bool isAlias(const QString& alias) {
            if (alias.isEmpty() || alias.size() > 32) return false;
            if (alias.at(0) < QLatin1Char('a') || alias.at(0) > QLatin1Char('z')) return false;
            for (const QChar c : alias)
                if (!((c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
                      || c == QLatin1Char('-')))
                    return false;
            return true;
        }

        /**
         * @brief How a remote person is shown: "name@alias", never with a leading '@'.
         * @param name Their username, or empty when not known yet ("#<userId>" is shown then).
         * @param userId Their userId.
         * @param alias Their server's alias here; empty when the link is gone (the name alone then).
         */
        inline QString shown(const QString& name, const QString& userId, const QString& alias) {
            const QString who = name.isEmpty() ? QLatin1Char('#') + userId : name;
            return alias.isEmpty() ? who : who + QLatin1Char('@') + alias;
        }

        /**
         * @brief The number a message, a reaction or a pin names a person by in the models (quint64 user ids).
         *
         * Someone here: their userId. Someone on a linked server: the top bit set over 63 bits of BLAKE2b of their
         * store key, the same on every device and never a userId this server gives (those stay below 2^63), so
         * "is it mine" and "is it theirs" still hold, and no remote person reads as user 0 or as a local member.
         * @return It; 0 when @p key is no key.
         */
        quint64 numericId(const QString& key);

        /** @return Whether a model's user number is a linked server's person's (numericId()). */
        inline bool isRemoteNumber(quint64 id) { return (id >> 63) != 0; }

        /**
         * @brief The id a file a linked server's person sent is parked under on this server (17g-3, protocol 61).
         *
         * hex(BLAKE2b-128("SynapSYS/plexus/file/v1" || senderServerFingerprint (32 raw bytes) || fileId (16 raw
         * bytes))), as the shared header says. Their server's file id means nothing here: the ids in a message from
         * them are rewritten to these before it is kept, so a message can never name a file of this server that its
         * sender did not push. Test vector (the server's unit test pins the same; tst_plexuspeople):
         * fingerprint 00 01 .. 1f, fileId f0 f1 .. ff -> fcf4e679abb16afc03d0ac570f003cf8.
         *
         * @param fingerprint The sender's server's fingerprint, 64 hex digits (any form normalFingerprint() reads).
         * @param fileId The id their message names, 32 lower-case hex digits.
         * @return The parked id, 32 lower-case hex digits; empty when either is off.
         */
        QString parkedFileId(const QString& fingerprint, const QString& fileId);

        /**
         * @brief The store key of an address no lookup found anyone at (17g-2b).
         *
         * The conversation opens as a found one does and its first message stays on this device, so the client never
         * shows whether a name exists (17g-2a decision 12). Its userId is 2^63 or more (63 bits of BLAKE2b over the
         * tag and the name in lower case, the top bit set): never one a server gives (those stay below 2^63), and the
         * same each time the address is written to.
         * @return It; empty when the tag or the name is off.
         */
        QString unansweredKey(const QString& tag, const QString& name);

        /** @return Whether @p key is an address no lookup found anyone at (unansweredKey()): nothing about it ever leaves. */
        inline bool isUnanswered(const QString& key) {
            return isRemote(key) && userIdOf(key).toULongLong() >= (quint64(1) << 63);
        }

        /**
         * @struct Address
         * @brief What someone typed as "name@alias".
         */
        struct Address {
            QString name;
            QString alias;
        };

        /**
         * @brief Reads "name@alias" as typed: a username (utils::isValidUsername), one '@', an alias. No leading '@' is taken (a mention).
         * @return It, or nothing when it is not one.
         */
        inline std::optional<Address> parseAddress(const QString& typed) {
            const QString text = typed.trimmed();
            const int at = text.indexOf(QLatin1Char('@'));
            if (at <= 0 || at != text.lastIndexOf(QLatin1Char('@')) || text.size() > 32 + 1 + 64) return std::nullopt;
            Address a{ text.left(at), text.mid(at + 1).toLower() };
            if (!utils::isValidUsername(a.name) || !isAlias(a.alias)) return std::nullopt;
            return a;
        }
    }
}
