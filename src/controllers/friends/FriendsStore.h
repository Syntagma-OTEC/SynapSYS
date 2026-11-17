/**
 * @file FriendsStore.h
 * @brief The friends record (Phase 17h): who this account's friends are, the requests both ways, and what it set for each.
 * @author SashexSRB
 *
 * Pure: no Qt objects, no files, no frames. DmFriendsController keeps one, seals it on the device and hands it to the
 * sync log as one item (friends:list), so every linked device has the same list and no server learns it.
 *
 * One entry per person, by "<fp>/<userId>" (fp empty for this server): a friend, a request this account sent, one it
 * got, or a removed one (kept as a tombstone, so a removal is not undone by an older copy). Each entry carries the
 * time it last changed; merging two copies keeps, per person, the later one (ties: the larger canonical form), the
 * same on every device. "Only friends" travels in the record too, with its own time.
 *
 * Tombstones are of two kinds with a budget each: a friend removed (or blocked), and a request that ended without a
 * friendship (ignored, withdrawn, canceled, dropped past the cap; "rq"), so strangers' requests never push a real
 * removal out. Whatever is pruned raises the watermark "rt" (the latest t pruned): an entry at or before it that one
 * copy lacks is gone, in either direction, so a device offline for long cannot bring back a friend removed meanwhile.
 *
 * The record as the sync log carries it (compact JSON, the entries sorted by key, defaults left out):
 *
 *   {"v":1,
 *    "of":{"on":true,"t":ms},                     "Only friends" and when it was set; absent while never set
 *    "e":[{"f":fp,"u":userId,"n":username,"a":alias,
 *          "s":0|1|2|3,                            friend, outgoing, incoming, removed
 *          "k":nickname,"c":since ms,
 *          "vf":true,"sh":true,                    verified, this account shares its status with them
 *          "rq":true,                              removed: a request that ended, not a friendship
 *          "t":ms}, …],
 *    "rt":ms}                                     the pruning watermark; absent while nothing was pruned
 *
 * Limits (D6): 1,000 friends, 100 requests out, 200 in (the oldest in goes past it), 100 friends with status
 * sharing on, 300 tombstones of each kind (the oldest go), nicknames of 64 characters. A record read from anywhere is held to
 * the same limits and shapes; whatever does not fit is left out.
 */

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <optional>

namespace synapsys::controller::friends {

    /** @brief Most friends one account keeps (MAX_FRIENDS). */
    inline constexpr int kMaxFriends = 1000;

    /** @brief Most requests this account has out at once. */
    inline constexpr int kMaxOutgoing = 100;

    /** @brief Most requests held for an answer; the oldest goes past it. */
    inline constexpr int kMaxIncoming = 200;

    /** @brief Most friends this account shares its status with (other servers only). */
    inline constexpr int kMaxSharing = 100;

    /** @brief Most removed friends remembered; the oldest go past it (the watermark keeps them gone). */
    inline constexpr int kMaxRemoved = 300;

    /** @brief Most ended requests remembered, a budget of their own. */
    inline constexpr int kMaxRemovedRequests = 300;

    /** @brief Longest nickname, in characters. */
    inline constexpr int kMaxNickname = 64;

    /** @brief Longest username or alias read from a record, in characters. */
    inline constexpr int kMaxName = 64;

    /** @brief Where a person stands. */
    enum class State { Friend = 0, Outgoing = 1, Incoming = 2, Removed = 3 };

    /** @brief One person in the record. */
    struct Entry {
        QString fp;              ///< Their server's fingerprint (64 lower-case hex); empty for this server.
        QString userId;          ///< Their id there (decimal), or "@<name>" for an address nobody answered at.
        QString username;        ///< As their server names them.
        QString alias;           ///< Their server's alias here when it was added; empty for this server.
        State state = State::Friend;
        QString nickname;        ///< This account's private nickname for them.
        qint64 since = 0;        ///< Friends: since when; a request: when it went or came.
        bool verified = false;   ///< Safety words compared.
        bool shareMyStatus = false; ///< This account shares its status with them (other servers only).
        bool requestOnly = false;   ///< Removed: a request that ended, never a friendship (its own tombstone budget).
        qint64 t = 0;            ///< When the entry last changed (ms since the epoch): the merge rule's clock.

        QString key() const { return fp + QLatin1Char('/') + userId; }

        /** @return The entry as the record writes it. */
        QJsonObject toJson() const;

        /** @return An entry read from a record; nothing when any field is off. */
        static std::optional<Entry> fromJson(const QJsonObject& o);

        bool operator==(const Entry& o) const;
        bool operator!=(const Entry& o) const { return !(*this == o); }
    };

    /** @return Whether @p fp is empty (this server) or 64 lower-case hex digits. */
    bool isFp(const QString& fp);

    /** @return Whether @p userId is a decimal id (1..20 digits, not 0) or "@<name>". */
    bool isPersonId(const QString& userId);

    /** @return @p text without control characters, trimmed, at most @p max characters (no half surrogate pair). */
    QString cleaned(const QString& text, int max);

    /** @return Whether entry @p a wins over @p b under the merge rule: the later t, else the larger canonical form. */
    bool wins(const Entry& a, const Entry& b);

    /**
     * @class FriendsStore
     * @brief The record in memory, its changes checked against the limits.
     */
    class FriendsStore {
    public:
        /** @brief What a change came to. */
        enum class Result {
            Ok,              ///< Changed.
            Unchanged,       ///< Already so.
            TooManyFriends,  ///< kMaxFriends reached.
            TooManyOutgoing, ///< kMaxOutgoing reached.
            TooManySharing,  ///< kMaxSharing reached.
            NotFound,        ///< No such person (in the state the change needs).
            Invalid          ///< A part is not valid.
        };

        /** @return Every entry, removed ones too, by key. */
        const QHash<QString, Entry>& entries() const { return entries_; }

        /** @return The entry of @p key, removed ones too. */
        std::optional<Entry> get(const QString& key) const;

        /** @return Whether @p key is a friend now. */
        bool isFriend(const QString& key) const;

        /** @return How many entries are in @p state. */
        int count(State state) const;

        /** @return How many friends this account shares its status with. */
        int sharing() const;

        /** @brief A request this account sends to them. */
        Result addOutgoing(const QString& fp, const QString& userId, const QString& username, const QString& alias, qint64 nowMs);

        /**
         * @brief A request they sent. Past kMaxIncoming the oldest held goes.
         * @param atMs When it came (its since).
         */
        Result addIncoming(const QString& fp, const QString& userId, const QString& username, const QString& alias, qint64 atMs,
                           qint64 nowMs);

        /** @brief They are a friend from @p sinceMs (a request answered either way); nickname and flags kept. */
        Result makeFriend(const QString& fp, const QString& userId, const QString& username, const QString& alias, qint64 sinceMs,
                          qint64 nowMs);

        /** @brief Removes a friend or drops a request either way (a tombstone stays: a request's in its own budget). */
        Result remove(const QString& key, qint64 nowMs);

        /** @brief Sets a friend's nickname (cleaned, at most kMaxNickname); empty clears it. */
        Result setNickname(const QString& key, const QString& nickname, qint64 nowMs);

        /** @brief Turns sharing this account's status with a friend on or off (at most kMaxSharing on). */
        Result setShareMyStatus(const QString& key, bool share, qint64 nowMs);

        /** @brief Marks a friend verified (safety words compared) or not. */
        Result setVerified(const QString& key, bool verified, qint64 nowMs);

        /** @brief Notes a person's current username (and alias): kept without changing the entry's time. */
        void noteName(const QString& key, const QString& username, const QString& alias);

        /** @return The pruning watermark: entries at or before it that a copy lacks are gone. */
        qint64 prunedThrough() const { return rt_; }

        /** @return "Only friends": friend requests from other servers come through, nothing else does. */
        bool onlyFriends() const { return onlyFriends_; }

        /** @brief Sets "Only friends". */
        Result setOnlyFriends(bool on, qint64 nowMs);

        /** @return The record as the sync log carries it: canonical, the same bytes for the same content. */
        QJsonObject toJson() const;

        /**
         * @brief Replaces the content with a record (a file read back).
         * @return Whether it was a record at all; entries that are off are left out.
         */
        bool load(const QJsonObject& record);

        /**
         * @brief Merges a record into this one: per person the later change wins, "Only friends" likewise.
         * @return Whether anything here changed.
         */
        bool merge(const QJsonObject& record);

        /** @brief Forgets everything (sign-out). */
        void clear();

    private:
        /** @brief Holds the limits after a load or merge: the oldest past each cap go (tombstones, incoming), the newest
         *         friends, outgoing and sharing flags past theirs are left out. Deterministic for the same content. */
        void enforceLimits();

        /** @brief Drops the oldest tombstones past kMaxRemoved / kMaxRemovedRequests, raising the watermark. */
        void pruneRemoved();

        /** @brief Puts an entry in place (its key valid). */
        void put(const Entry& e) { entries_.insert(e.key(), e); }

        QHash<QString, Entry> entries_;
        bool onlyFriends_ = false;
        qint64 onlyFriendsT_ = 0;
        qint64 rt_ = 0;   ///< The latest t of any tombstone pruned here or in a copy merged.
    };

    /**
     * @class PresenceBook
     * @brief Friends' presence as their sealed presence messages told it (other servers only), per sending device.
     *
     * Each message is good until its own until, never more than kValidMs past when it came. The shown presence is the
     * most present of the devices' fresh ones; none fresh is Offline while they were heard from lately (they share),
     * else Unknown.
     */
    class PresenceBook {
    public:
        /** @brief How long one presence counts at most (D4: refreshed every 10 minutes, each valid 25). */
        static constexpr qint64 kValidMs = 25LL * 60 * 1000;

        /** @brief How often this account refreshes what it shares while online or away. */
        static constexpr qint64 kRefreshMs = 10LL * 60 * 1000;

        /** @brief Heard from within this long: they share (none fresh shows Offline, not Unknown). */
        static constexpr qint64 kSharesForMs = 24LL * 60 * 60 * 1000;

        /** @brief Most devices kept per friend, and most friends kept. */
        static constexpr int kMaxDevices = 16;
        static constexpr int kMaxPeople = 2 * kMaxSharing;

        /** @brief What is shown. */
        enum class Shown { Unknown, Online, Away, Offline };

        /**
         * @brief Takes one presence message.
         * @param key The friend.
         * @param deviceId The sending device.
         * @param state online, away or offline.
         * @param untilMs As it said; bounded by now + kValidMs.
         * @param nowMs This device's clock.
         * @return Whether it was taken.
         */
        bool note(const QString& key, const QString& deviceId, const QString& state, qint64 untilMs, qint64 nowMs);

        /** @return What @p key shows at @p nowMs. */
        Shown shown(const QString& key, qint64 nowMs) const;

        /** @return Whether @p key was heard from within kSharesForMs. */
        bool shares(const QString& key, qint64 nowMs) const;

        /** @brief Forgets one friend, or everyone. */
        void forget(const QString& key) { people_.remove(key); }
        void clear() { people_.clear(); }

        /** @return The next time anything shown changes by itself (an expiry), or 0 when nothing will. */
        qint64 nextChange(qint64 nowMs) const;

    private:
        struct Heard {
            Shown state = Shown::Offline;
            qint64 untilMs = 0;
        };
        struct Person {
            QHash<QString, Heard> devices;
            qint64 lastMs = 0;
        };
        QHash<QString, Person> people_;
    };

    /**
     * @class PresencePacer
     * @brief This device's presence sends, coalesced and paced (M3 of the 17h review).
     *
     * Every presence is a DM, and the account's DMs share one budget on its server (CHAT_RATE_LIMIT, 30 per 10 s for all
     * its devices). So presence keeps to kPerWindow per kWindowMs per device, one at least kGapMs after the other, and
     * yields to what else this device sends (each of those takes one presence's place in the window): real DMs go first.
     * Only the latest state per friend waits; a newer one replaces it in place.
     */
    class PresencePacer {
    public:
        static constexpr int kPerWindow = 10;
        static constexpr qint64 kWindowMs = 10LL * 1000;
        static constexpr qint64 kGapMs = kWindowMs / kPerWindow;

        /** @brief One send that may go now. */
        struct Send {
            QString peer;
            QString state;
        };

        /** @brief Queues @p state for @p peer; one already queued for them takes the new state in its place. */
        void queue(const QString& peer, const QString& state);

        /** @brief Forgets what waits for @p peer. */
        void drop(const QString& peer);

        /** @return What waits for @p peer, if anything. */
        std::optional<QString> queued(const QString& peer) const;

        /**
         * @return The next send, when the budget allows one at @p nowMs (and notes it as sent); nothing otherwise.
         * @param otherSends This device's other DMs within the window before @p nowMs.
         */
        std::optional<Send> take(qint64 nowMs, int otherSends);

        /** @return How many presence sends the window before @p nowMs still allows besides @p otherSends. */
        int room(qint64 nowMs, int otherSends) const;

        /** @brief Notes a presence sent outside take() (the quit's offline). */
        void noteSent(qint64 nowMs);

        /** @return When take() may give something next (>= @p nowMs), or 0 when nothing waits. */
        qint64 nextDue(qint64 nowMs, int otherSends) const;

        int size() const { return static_cast<int>(order_.size()); }
        void clear();

    private:
        /** @brief Forgets sends older than the window. */
        void trim(qint64 nowMs) const;

        QList<QString> order_;            ///< Peers waiting, oldest first.
        QHash<QString, QString> states_;  ///< Peer -> the state waiting.
        mutable QList<qint64> sent_;      ///< Presence sent within the window, oldest first.
    };

    /**
     * @class OwnDevices
     * @brief The presence this account's other devices sent (their copies): which device refreshes it.
     *
     * Friends show the most present of an account's devices, so only the most present one needs to refresh (ties: the
     * smaller device id). A device whose word runs out (it quit without saying so) stops counting after kValidMs.
     */
    class OwnDevices {
    public:
        /** @return online 2, away 1, offline 0; anything else -1. */
        static int rankOf(const QString& state);

        /** @brief Notes one of the account's other devices' presence (bounded as PresenceBook bounds it). */
        void note(const QString& deviceId, const QString& state, qint64 untilMs, qint64 nowMs);

        /** @return Whether @p self, showing @p state, refreshes: no other fresh device ranks above it, or the same with a smaller id. */
        bool refresher(const QString& self, const QString& state, qint64 nowMs) const;

        /** @return Whether another fresh device shows at least as present as @p state (this one's offline changes nothing shown). */
        bool covered(const QString& self, const QString& state, qint64 nowMs) const;

        /** @return The next time one runs out, or 0. */
        qint64 nextExpiry(qint64 nowMs) const;

        void clear() { devices_.clear(); }

    private:
        struct Heard {
            int rank = 0;
            qint64 untilMs = 0;
        };
        QHash<QString, Heard> devices_;
    };

}
