/**
 * @file SyncEntry.h
 * @brief One entry of the account's sync log, its clock and its item keys (linked devices, 17d-2).
 * @author SashexSRB
 *
 * An entry is what one device wrote about one item, sealed by SyncCrypto. Its
 * plaintext is compact JSON:
 *
 *   {d: deviceId,                      the writing device (32 lower-case hex)
 *    c: counter,                       per writing device, from 1, one up per entry
 *    p: b64 BLAKE2b-256,               of that device's previous entry plaintext (32 zero bytes for c = 1)
 *    t: {ms, n, d},                    hybrid logical clock (Hlc)
 *    k: item key,                      see SyncKeys
 *    v: value | null}                  null deletes the item
 *
 * Further fields are kept by nobody and ignored on reading. The hash a chain
 * keeps (SyncChain) is over the plaintext bytes exactly as sealed, never a
 * re-serialization.
 *
 * Clock: ms = max(wall, last.ms); n counts within one ms; order (ms, n, d).
 * Of two entries of one item key the later by that order wins (last writer
 * wins, wins()), on every device alike.
 *
 * Item keys (SyncKeys), one family each:
 *   read:<channel|dm>:<id>    read state           saved:<id>          saved message
 *   pin:<conv>:<msgId>        DM pin               verified:<userId>   verified flag + fingerprint
 *   agree:<userId>            history agreement    note:<userId>       member note
 *   fav:<channelId>           favourite channel    notify:<scope>:<id> notification setting
 *   devname:<deviceId>        device name          msg:<peer>:<msgId>  kept message (once)
 *   edit:<peer>:<msgId>       its latest edit      del:<peer>:<msgId>  its deletion (once)
 *   sys:history               the history switch, as the device that turned it said it, with its heads
 *   ident:dm                  the DM identity's private keys (17d-3), for a device that recovers the account
 *   hint:<userId>             the unverified banner dismissed (17b)
 *   pref:verifiedOnly         "Only accept direct messages from verified contacts" (17b)
 *   friends:list              the friends record (17h): the whole list, merged per person (FriendsStore.h)
 * Account keys never go to the log ("ackeys:" is refused). Every part but the
 * last holds no ':'; ids of people are decimal; no part is empty.
 */

#pragma once

#include "SyncCrypto.h"

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QtGlobal>

#include <optional>

namespace synapsys::network {

    /**
     * @struct Hlc
     * @brief A hybrid logical clock value: {ms, n, d}.
     */
    struct Hlc {
        qint64 ms = 0;   ///< Wall time in ms, never behind the last value seen.
        quint32 n = 0;   ///< Counter within one ms.
        QString d;       ///< The device that made it (32 lower-case hex); breaks ties.

        /** @return Whether ms is in 0..2^53, and d is a device id. */
        bool isValid() const;

        /** @return Negative, zero or positive as @p a is before, the same as, or after @p b, by (ms, n, d). */
        static int compare(const Hlc& a, const Hlc& b);

        /** @return {ms, n, d}. */
        QJsonObject toJson() const;

        /** @return It, read strictly; nothing when anything is off. */
        static std::optional<Hlc> fromJson(const QJsonValue& value);

        bool operator==(const Hlc& o) const { return compare(*this, o) == 0; }
        bool operator<(const Hlc& o) const { return compare(*this, o) < 0; }
    };

    /**
     * @class HlcClock
     * @brief One device's clock: hands out values that only go up (unless the last ran far ahead, see tick()).
     */
    class HlcClock {
    public:
        /** @param deviceId This device (32 lower-case hex). */
        explicit HlcClock(const QString& deviceId = {}, const Hlc& last = {});

        /** @brief A last value further ahead of the wall clock than this is not written after. */
        static constexpr qint64 kMaxBehindMs = 24LL * 60 * 60 * 1000;

        /** @brief Where a write goes instead then: this far after the wall clock. */
        static constexpr qint64 kClampAheadMs = 60 * 1000;

        /**
         * @brief A value for a local write.
         *
         * When the last value is more than kMaxBehindMs ahead of the wall
         * clock (a clock that ran ahead, or a value read from one), the
         * write goes to wall + kClampAheadMs instead: readers refuse what is
         * stamped more than a day ahead, so writing after it would only make
         * every later write of this device count for nothing.
         *
         * @param wallMs The wall clock, in ms since the epoch.
         * @return ms = max(wall, last.ms); n one above last.n when ms stays, else 0.
         */
        Hlc tick(qint64 wallMs);

        /**
         * @brief Takes in a value read from another device, so the next tick() is after it.
         * @return The value this event gets (after both the last one and @p remote).
         */
        Hlc merge(const Hlc& remote, qint64 wallMs);

        /** @return The last value handed out or merged. */
        Hlc last() const { return last_; }

    private:
        QString deviceId_;
        Hlc last_;
    };

    /**
     * @class SyncEntry
     * @brief The plaintext of one log entry: parse, serialize, hash, compare.
     */
    class SyncEntry {
    public:
        /** @brief Size of the previous-entry hash, in bytes. */
        static constexpr int kHashBytes = 32;

        /** @brief Largest counter (JSON carries integers exactly up to 2^53). */
        static constexpr quint64 kMaxCounter = 9007199254740992ULL;

        /**
         * @struct Head
         * @brief Where one writing device's chain stands: its last counter and that entry's hash.
         */
        struct Head {
            quint64 c = 0;    ///< 0 for nothing yet.
            QByteArray hash;  ///< BLAKE2b-256 of entry c's plaintext; empty while c is 0.

            bool operator==(const Head& o) const { return c == o.c && hash == o.hash; }
            bool operator!=(const Head& o) const { return !(*this == o); }
        };

        /**
         * @struct Draft
         * @brief What to write, before a chain gives it a counter: key, value, kind and once.
         */
        struct Draft {
            QString key;
            QJsonValue value;                               ///< Null deletes.
            SyncCrypto::Kind kind = SyncCrypto::Kind::Item;
            bool once = false;                              ///< The server refuses a second one of the tag.

            /** @return Whether the key is valid (an empty key marks a refused draft). */
            bool isValid() const { return !key.isEmpty(); }
        };

        QString device;        ///< d
        quint64 counter = 0;   ///< c
        QByteArray prev;       ///< p, 32 bytes
        Hlc hlc;               ///< t
        QString key;           ///< k
        QJsonValue value;      ///< v; null deletes

        /** @return Whether every field is well-formed. */
        bool isValid() const;

        /** @return The compact JSON plaintext (what is sealed and hashed). */
        QByteArray serialize() const;

        /**
         * @brief Reads a plaintext strictly (unknown extra fields are ignored).
         * @return It, or nothing when it is not JSON, a field is missing or malformed, or the key is not valid.
         */
        static std::optional<SyncEntry> parse(const QByteArray& plaintext);

        /** @return BLAKE2b-256 of @p plaintext: what the next entry's p and a chain's head carry. */
        static QByteArray hash(const QByteArray& plaintext);

        /** @return Whether an entry stamped @p incoming replaces the item last written at @p held. */
        static bool wins(const Hlc& incoming, const Hlc& held) { return Hlc::compare(incoming, held) > 0; }

        /**
         * @brief The next entry of a device's own chain.
         * @param prevHead Where the device's chain stands (SyncChain::head() of the device).
         * @param deviceId The writing device.
         * @param t Its clock's tick().
         * @param draft What to write.
         * @return c = prevHead.c + 1, p = prevHead.hash (32 zeros for c = 1); invalid (counter 0) when
         *         an argument is malformed.
         */
        static SyncEntry next(const Head& prevHead, const QString& deviceId, const Hlc& t, const Draft& draft);

        /** @return An item draft (kind Item, not once); invalid for a message family or a bad key. */
        static Draft item(const QString& key, const QJsonValue& value);

        /**
         * @brief A kept message: msg:<peer>:<id>, once.
         * @param record The history record (own, body, ts, ...), as the history store keeps it.
         */
        static Draft message(const QString& peerUserId, const QString& messageId, const QJsonObject& record);

        /** @brief Its latest edit: edit:<peer>:<id> {body, ts}, not once (the later edit wins). */
        static Draft edit(const QString& peerUserId, const QString& messageId, const QString& body, qint64 editedAtMs);

        /** @brief Its deletion: del:<peer>:<id> {ts}, once. */
        static Draft removal(const QString& peerUserId, const QString& messageId, qint64 deletedAtMs);

        /** @return Whether @p id is 32 lower-case hex digits. */
        static bool isDeviceId(const QString& id);
    };

    /**
     * @namespace SyncKeys
     * @brief Item keys: build, check, take apart.
     */
    namespace SyncKeys {

        /** @brief The key families; see the file comment. */
        enum class Family { Read, Saved, Pin, Verified, Agree, Note, Fav, Notify, DevName, Msg, Edit, Del, Sys, Ident, Hint, Pref, Friends };

        /** @brief Longest key, in UTF-8 bytes. */
        constexpr int kMaxKeyBytes = 512;

        /** @return The family of @p key, or nothing when the key is not valid. */
        std::optional<Family> family(const QString& key);

        /** @return Whether @p key is a valid item key. */
        inline bool isValid(const QString& key) { return family(key).has_value(); }

        /** @return Whether @p family is a message family (msg, edit, del): kind Message, dropped first. */
        bool isMessageFamily(Family family);

        /** @return Whether @p key is valid and of a message family. */
        bool isMessageKey(const QString& key);

        /**
         * @struct MessageRef
         * @brief The conversation and message a message key names.
         */
        struct MessageRef {
            Family family = Family::Msg;
            QString peerUserId;
            QString messageId;
        };

        /** @return Who and which message a msg/edit/del key names; nothing for any other key. */
        std::optional<MessageRef> messageRef(const QString& key);

        // Builders: an empty string when a part is not valid.
        QString read(const QString& scope, const QString& id);        ///< scope "channel" or "dm".
        QString saved(const QString& messageId);
        QString pin(const QString& conversation, const QString& messageId);
        QString verified(const QString& userId);
        QString agree(const QString& userId);
        QString note(const QString& userId);
        QString fav(const QString& channelId);
        QString notify(const QString& scope, const QString& id);
        QString devname(const QString& deviceId);
        QString msg(const QString& peerUserId, const QString& messageId);
        QString edit(const QString& peerUserId, const QString& messageId);
        QString del(const QString& peerUserId, const QString& messageId);
        QString sys(const QString& name);                              ///< "history" only.
        QString ident();                                               ///< "ident:dm".
        QString hint(const QString& userId);                           ///< "hint:<userId>".
        QString pref(const QString& name);                             ///< "verifiedOnly" only.
        QString friends();                                             ///< "friends:list" (17h).
    }

}
