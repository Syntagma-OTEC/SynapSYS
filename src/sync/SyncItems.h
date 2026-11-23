/**
 * @file SyncItems.h
 * @brief What the sync log's controller keeps between frames: link hashes, the item ledger, the writer (17d-2).
 * @author SashexSRB
 *
 * Pure: no Qt objects, no files, no frames; SyncLogController drives them.
 *
 * Link hashes. An entry's p names the entry before it by a hash of its
 * stub, the entry with its value replaced by the value's hash, not of the
 * whole plaintext. A message entry the server refuses as a second copy
 * (EXISTS), or while the history switch is off (DISABLED), is then sent
 * again as its stub (kind 4, Tombstone): the same link, a few hundred
 * bytes, and the device's chain has no hole. Chains, heads and snapshot
 * heads all carry link hashes.
 *
 * The ledger. Per item key the clock of the write held here and a hash of
 * its value, so a change of a store is told from a value read back from
 * the log, and last writer wins decides between two writes. Message keys
 * seen in the log are kept apart as short hashes, so the bootstrap does not
 * send what another device sent already; deleted messages too, so no copy
 * brings one back, and edits that came before their message, held until it does.
 *
 * The writer. Drafts in, frames out: it numbers and links this device's
 * entries as it seals them, one frame at a time, and settles each answer:
 * stored entries are done; EXISTS makes a stub of a once entry, DISABLED
 * and INVALID_FORMAT of a message entry (kind 2); LOG_FULL makes a stub of
 * a msg entry only. Everything else, items, edits and deletions among
 * them, goes again later as it was. What is in flight when a connection
 * drops goes again as it was: the same plaintext, so a reader sees the
 * same link either way. An unclean exit can leave the log ahead of the
 * writer's kept head: catchUp() moves on from there, so no counter goes twice.
 *
 * The gate (SyncGate) says whose entries count; the cursor (SyncCursor) how
 * far the log was asked for and how far it was applied; the fold limit
 * (SyncFoldLimit) how far a compaction may replace the log.
 */

#pragma once

#include "SyncCrypto.h"
#include "SyncEntry.h"

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <algorithm>
#include <optional>

namespace synapsys::network {

    namespace SyncLink {
        /** @return BLAKE2b-256 of the value as compact JSON (inside an array, so null and scalars hash too). */
        QByteArray valueHash(const QJsonValue& value);

        /** @return @p entry with its value replaced by {vh: base64 valueHash()}. */
        SyncEntry stubOf(const SyncEntry& entry);

        /** @return The hash the next entry's p carries: of the stub (a Tombstone is one already). */
        QByteArray linkHash(const SyncEntry& entry, SyncCrypto::Kind kind);

        /** @return Whether @p entry is a well-formed stub: its value {vh: 32 bytes} and nothing else. */
        bool isStub(const SyncEntry& entry);

        /** @return The string a stub's tag is made over: "stub:<device>:<counter>". */
        QString stubTagKey(const QString& device, quint64 counter);

        /** @return The string a snapshot page's tag is made over: "snap:<compactionId>:<index>". */
        QString pageTagKey(const QString& compactionId, int index);
    }

    /**
     * @struct SyncGate
     * @brief Which writers' entries count.
     *
     * An entry counts only when its device was on a verified list of the
     * account's own devices; not when the device was removed before the
     * entry's seq (nor from a sibling at all, then); not when it is sealed
     * under an SK older than the newest well after the newest came into use,
     * unless its device is still listed (a sibling without the new keys yet);
     * never when stamped more than a day ahead (its link still counts then,
     * its content does not).
     *
     * A snapshot page carries every writer's entries, so neither the list
     * nor a removal decides it: the SK and its tag say it is the account's.
     * Only the older-SK rule applies to it.
     */
    struct SyncGate {
        static constexpr qint64 kSkvSlack = 1024;                     ///< Seqs an older SK may still come after the newer.
        static constexpr qint64 kAheadMs = 24LL * 60 * 60 * 1000;     ///< Stamps further ahead are refused.
        static constexpr int kMaxIds = 4096;

        /** @brief What the gate makes of one row. */
        enum class Verdict {
            Counts,      ///< Taken.
            Unknown,     ///< Its writer is on no list seen here (the list may be newer): ask for it.
            Removed,     ///< Not taken: its writer was removed before this seq (or it came from a sibling then).
            Refused,     ///< Not taken: an older SK where it may not be.
            Ahead,       ///< Stamped more than a day ahead: its link counts, its content does not.
            Stale        ///< Unreadable here for kStaleAfterMs since first met (17d-3): a fold goes over it.
        };

        /** @brief A row this device cannot open is folded over this long after it first met it. */
        static constexpr qint64 kStaleAfterMs = 7LL * 24 * 60 * 60 * 1000;

        /**
         * @brief Whether a row this device cannot open is folded over as Stale (17d-3).
         *
         * Only an entry sealed under an SK version this device holds no key
         * of at all, and only when that version is one its ring should have
         * (no newer than the newest it holds: a newer one is still on its
         * way) or another of the account's devices said it holds none of it
         * either (keys-none); a week after the row was first met. Never a row
         * an SK held here fails to open (damaged or forged: no reason to drop
         * the rows around it), and never a snapshot page.
         *
         * @param page Whether the row is a snapshot page.
         * @param missingSk Whether no SK of its version is held here.
         * @param rowSkv The version the row names.
         * @param heldVersion The newest SK version held here.
         * @param absentElsewhere Whether a sibling said it holds no SK of that version.
         * @param firstMetMs When this device first met the row (0: not noted).
         * @param nowMs Now.
         */
        static bool goesStale(bool page, bool missingSk, quint32 rowSkv, quint32 heldVersion, bool absentElsewhere,
                              qint64 firstMetMs, qint64 nowMs) {
            if (page || !missingSk || rowSkv == 0 || firstMetMs <= 0) return false;
            if (rowSkv > heldVersion && !absentElsewhere) return false;
            return nowMs - firstMetMs >= kStaleAfterMs;
        }

        QSet<QString> listed;              ///< Ever on a verified own list (and this device).
        QSet<QString> current;             ///< On the list now.
        QHash<QString, qint64> removedAt;  ///< Removed devices: the last seq they may have written.
        quint32 skv = 0;                   ///< The newest SK version held.
        qint64 skvSince = 0;               ///< From about which seq it was in use (0: not known yet).

        /** @return What an entry of @p device at @p seq (0 from a sibling) sealed under @p skv (0: not known) is. */
        Verdict judge(const QString& device, qint64 seq, quint32 skv, const Hlc* t, qint64 nowMs) const;

        /** @return What a snapshot page @p device wrote at @p seq under @p skv is: Counts or Refused. */
        Verdict judgePage(const QString& device, qint64 seq, quint32 skv) const;

        /** @return Whether an entry of @p device at @p seq (0 from a sibling) sealed under @p skv (0: not known) counts. */
        bool admits(const QString& device, qint64 seq, quint32 skv, const Hlc* t, qint64 nowMs) const {
            return judge(device, seq, skv, t, nowMs) == Verdict::Counts;
        }

        /** @return Whether @p t is no more than a day ahead of @p nowMs. */
        static bool inTime(const Hlc& t, qint64 nowMs) { return t.ms <= nowMs + kAheadMs; }

        /** @brief A verified list as it is now. @return The devices gone from it since the last (removed now, at @p seq). */
        QStringList takeList(const QStringList& ids, const QString& self, qint64 seq);

        /** @brief @p device left the account: what it wrote after @p seq does not count. @return Whether it was new. */
        bool remove(const QString& device, qint64 seq);

        /** @brief A row sealed under @p rowSkv at @p seq: the newest SK's start moves back to the first row under it. */
        void noteRow(quint32 rowSkv, qint64 seq);

        /** @brief This device holds SK version @p version from now, the log read up to @p seq. */
        void noteKeys(quint32 version, qint64 seq);

        QJsonObject toJson() const;
        static SyncGate fromJson(const QJsonObject& obj);

        // --- Seeds (17d-3) ---

        /** @brief Most devices a seed names: the keyring wrap and the link transfer carry one. */
        static constexpr int kMaxSeed = 256;

        /**
         * @struct Seed
         * @brief Who wrote to the log, as a trusted source says: the keyring wrap (sealed under CK) or
         *        the link transfer (from an own device, under the link's key).
         */
        struct Seed {
            QStringList listed;                ///< Ever on a verified own list there.
            QHash<QString, qint64> removedAt;  ///< Of those, the removed ones: the last seq they may have written.
        };

        /** @return This gate as a seed, {listed: [ids], removed: {id: seq}}: removed devices first, at most kMaxSeed. */
        QJsonObject seedJson() const;

        /**
         * @brief A seed, strictly: device ids only, at most kMaxSeed, each removed one listed, seqs whole
         *        numbers from 0. Nothing when anything is off.
         */
        static std::optional<Seed> parseSeed(const QJsonObject& obj);

        /**
         * @brief Takes a trusted seed: its devices are writers here too. A removed one counts up to the
         *        later of the two removals known; a device listed now is left as it is.
         * @return The seeded devices that are neither listed now nor removed in the seed: removed once
         *         the first whole read ends (where nothing tells when they left).
         */
        QStringList takeSeed(const Seed& seed);
    };

    /**
     * @class SyncUnknownHold
     * @brief Rows of writers on no list, held through a device's first whole read from seq 0 (17d-3).
     *
     * A device that joins after a removal may meet the removed device's rows before it knows that
     * device was ever the account's (a seed still on its way). Its first read from the log's start
     * holds such rows instead of dropping them; when the read ends, those whose writer the gate
     * lists by then are taken, the rest dropped (no chain moves for them: any gap stays shown).
     * A later read never holds: it has no reason to expect a seed.
     */
    class SyncUnknownHold {
    public:
        /** @brief Most rows held; past it a row is dropped as before. */
        static constexpr int kMaxHeld = 65536;

        /** @brief A read begins after @p cursor: only one from the start holds. */
        void begin(qint64 cursor) { active_ = cursor <= 0; }

        /** @return Whether rows of unknown writers are held now. */
        bool active() const { return active_; }

        /** @return Whether rows of @p device are held already (the list was asked for them once). */
        bool holds(const QString& device) const { return devices_.contains(device); }

        /** @brief Holds the row at @p seq of @p device. @return false when not holding (dropped as before). */
        bool hold(qint64 seq, const QString& device);

        /** @return The first row held; 0 when none. */
        qint64 firstSeq() const { return rows_.isEmpty() ? 0 : rows_.firstKey(); }

        /** @return Rows held. */
        int size() const { return static_cast<int>(rows_.size()); }

        /** @brief What the end of the read made of the rows held. */
        struct Outcome {
            QList<qint64> taken;   ///< Their writer is listed now, in seq order.
            QList<qint64> dropped; ///< Still on no list.
        };

        /** @brief The read ended: each row by its writer as @p gate lists it now. Holding stops. */
        Outcome end(const SyncGate& gate);

    private:
        bool active_ = false;
        QMap<qint64, QString> rows_;
        QSet<QString> devices_;
    };

    /**
     * @class SyncFoldLimit
     * @brief How far a fold's first pass goes: up to the row before the first one that does not count.
     *
     * The commit replaces every row up to where pass 1 stopped. A row the
     * fold refused, or whose writer it does not know yet, may count for
     * another device (or for this one, with a newer list or keys), so it
     * must outlive the fold: pass 1 ends right before it.
     *
     * Two kinds of row never count anywhere and do not stop it: one its
     * writer wrote after it was removed (dropped with the fold), and one
     * stamped too far ahead (its link is folded, its content is not), as
     * every reader takes them. Nor does a row this device has not been able
     * to open for a week under an SK it lacks (17d-3, Stale: goesStale()):
     * its content and its link go, and the writer's chain keeps the hole,
     * which every reader sees.
     */
    class SyncFoldLimit {
    public:
        /**
         * @brief The next row, in seq order, with what was made of it.
         * @return Whether it is folded: only while every row so far counted.
         */
        bool take(qint64 seq, SyncGate::Verdict verdict);

        /** @return Whether pass 1 met a row it may not fold over. */
        bool stopped() const { return stoppedAt_ > 0; }

        /** @return The row it stopped before; 0 if none. */
        qint64 stoppedAt() const { return stoppedAt_; }

        /** @return The last row folded; 0 if none. */
        qint64 last() const { return last_; }

        /** @return Whether it stopped at a writer on no list (the list is asked for again). */
        bool unknownWriter() const { return unknown_; }

        /** @return Rows folded over and dropped: written by a device after its removal. */
        int dropped() const { return dropped_; }

        /** @return Rows whose content was skipped for its clock (their links folded). */
        int ahead() const { return ahead_; }

        /** @return Rows folded over as unreadable for a week (Stale). */
        int stale() const { return stale_; }

    private:
        qint64 last_ = 0;
        int dropped_ = 0;
        int ahead_ = 0;
        int stale_ = 0;
        qint64 stoppedAt_ = 0;
        bool unknown_ = false;
    };

    /**
     * @struct SyncCursor
     * @brief How far the log was asked for, and how far it was applied.
     *
     * The next READ starts after read(); the state file keeps saved(): never
     * past an entry not applied yet, nor past the first page of a snapshot
     * not read whole, so after a restart nothing is skipped.
     */
    class SyncCursor {
    public:
        qint64 read() const { return read_; }
        qint64 applied() const { return applied_; }

        /** @brief Rows up to @p seq were handed over (or looked at and left out, the server's upto). */
        void noteRead(qint64 seq) { read_ = std::max(read_, seq); }

        /** @brief Everything up to @p seq is in the stores. */
        void noteApplied(qint64 seq) { applied_ = std::max(applied_, seq); }

        /** @brief A snapshot's pages started at @p firstSeq (0: none open). */
        void setOpenSnapshot(qint64 firstSeq) { snapshot_ = firstSeq; }

        /** @brief Rows from @p firstSeq on are held for the end of the read (SyncUnknownHold; 0: none). */
        void setHeld(qint64 firstSeq) { held_ = firstSeq; }

        /** @return What the state file keeps. */
        qint64 saved() const {
            qint64 out = snapshot_ > 0 ? std::min(applied_, snapshot_ - 1) : applied_;
            if (held_ > 0) out = std::min(out, held_ - 1);
            return out;
        }

        /** @brief After a restart: both from what was kept. */
        void restore(qint64 saved) { read_ = applied_ = std::max<qint64>(0, saved); snapshot_ = held_ = 0; }

    private:
        qint64 read_ = 0;
        qint64 applied_ = 0;
        qint64 snapshot_ = 0;
        qint64 held_ = 0;
    };

    /**
     * @class SyncLedger
     * @brief Per item key the clock and value hash held here; the message keys seen.
     */
    class SyncLedger {
    public:
        /** @brief Most items kept; past it new keys are neither logged nor taken. */
        static constexpr int kMaxItems = 50000;

        /** @brief Most message keys remembered as seen. */
        static constexpr int kMaxSeen = 500000;

        struct Item {
            Hlc t;
            QByteArray vh;   ///< valueHash() of what is held; of null for a deletion.
        };

        /** @return The item held for @p key, if any. */
        std::optional<Item> item(const QString& key) const;

        /**
         * @brief An entry read: taken if it is later than what is held (or nothing is).
         * @return Whether it won: the caller applies it to the store.
         */
        bool offer(const QString& key, const Hlc& t, const QJsonValue& value);

        /** @brief This device's own write of @p key. */
        void noteLocal(const QString& key, const Hlc& t, const QJsonValue& value);

        /**
         * @brief What changed in a store since the ledger last saw it.
         * @param prefix The store's keys start with it.
         * @param current Every key it holds now, with its value (deleted and default ones absent).
         * @return Changed keys with their new value; null for a key gone since.
         */
        QList<QPair<QString, QJsonValue>> changes(const QString& prefix, const QMap<QString, QJsonValue>& current) const;

        /** @brief Whether a message key was seen in the log or sent from here. */
        bool seen(const QString& messageKey) const;

        /** @brief Notes a message key as seen. */
        void markSeen(const QString& messageKey);

        /** @brief Forgets the seen message keys (the history switch went off: the server deleted them); deletions stay. */
        void clearSeen() { seen_.clear(); }

        /** @brief Notes a message as deleted: its msg entry is never taken again (from a snapshot or a sibling). */
        void markRemoved(const QString& messageKey);

        /** @return Whether the message @p messageKey ("msg:<peer>:<id>") was deleted. */
        bool removed(const QString& messageKey) const;

        /** @brief Most edits held for messages not here yet. */
        static constexpr int kMaxHeldEdits = 4096;

        /** @brief An edit read before its message: held (the later one per key) until the message comes. */
        void holdEdit(const QString& editKey, const Hlc& t, const QJsonValue& value);

        /** @return The edit held for @p editKey, if any. */
        std::optional<QPair<Hlc, QJsonValue>> heldEdit(const QString& editKey) const;

        void dropEdit(const QString& editKey) { held_.remove(editKey); }
        int heldEdits() const { return static_cast<int>(held_.size()); }

        int size() const { return static_cast<int>(items_.size()); }
        int seenCount() const { return static_cast<int>(seen_.size()); }

        QJsonObject toJson() const;
        static std::optional<SyncLedger> fromJson(const QJsonObject& obj);

    private:
        static quint64 shortHash(const QString& key);

        QHash<QString, Item> items_;
        QSet<quint64> seen_;
        QSet<quint64> removed_;    ///< Deleted messages, by their msg key.
        QHash<QString, QPair<Hlc, QJsonValue>> held_;   ///< Edits whose message is not here yet.
    };

    /**
     * @class SyncWriter
     * @brief This device's drafts, numbered and linked as they are sealed; each frame's answer settled.
     */
    class SyncWriter {
    public:
        /** @brief Most drafts waiting; the bootstrap waits past half of it, item changes past all of it. */
        static constexpr qint64 kMaxDraftBytes = 8LL * 1024 * 1024;

        /** @brief A draft: the entry to be, its clock, and the files it asks the server to keep. */
        struct Pending {
            SyncEntry::Draft draft;
            Hlc t;
            QStringList pins;
        };

        /** @brief One entry of a frame. */
        struct Out {
            SyncEntry entry;               ///< As sealed; for a stub, the stub.
            SyncCrypto::Kind kind = SyncCrypto::Kind::Item;
            bool once = false;
            QString tagKey;                ///< The string its tag is made over.
            QStringList pins;
            QByteArray plaintext;          ///< What goes up.
            QByteArray full;               ///< The whole entry for the device's own cache (== plaintext unless a stub).
            SyncCrypto::Kind fullKind = SyncCrypto::Kind::Item;
            QByteArray link;               ///< linkHash() of it.
        };

        /** @brief What the server said of one entry. */
        struct Result {
            qint64 seq = 0;                ///< > 0: stored.
            QString error;                 ///< EXISTS, LOG_FULL, DISABLED, INVALID_FORMAT, NO_COMPACTION, or empty.
        };

        /** @brief What settle() found. */
        struct Settled {
            QList<Out> stored;             ///< In frame order.
            bool logFull = false;          ///< Some entry did not fit: compact.
            bool disabled = false;         ///< Some message entry met the switch off.
            bool retry = false;            ///< Some entry was refused and goes again: wait before the next frame.
        };

        SyncWriter() = default;
        explicit SyncWriter(const QString& deviceId) : deviceId_(deviceId) {}

        QString deviceId() const { return deviceId_; }

        /** @brief This device's head as sealed so far (in flight and kept for later included). */
        SyncEntry::Head head() const { return head_; }

        /**
         * @brief Takes up this device's head as the log has it, when nothing was kept here (a lost state file).
         * @return Whether it was taken: only before anything was sealed.
         */
        bool adoptHead(const SyncEntry::Head& head);

        /**
         * @brief The log holds more of this device's entries than this writer sealed (an unclean exit).
         *
         * The head moves up to the log's; whatever was sealed here and not
         * answered becomes a draft again, numbered after it, so no counter
         * is used twice. Only while nothing is in flight.
         *
         * @return Whether the head moved.
         */
        bool catchUp(const SyncEntry::Head& logged);

        /** @brief Adds a draft. @return false when it is not valid or the queue is full. */
        bool enqueue(const SyncEntry::Draft& draft, const Hlc& t, const QStringList& pins = {});

        /** @return Bytes of drafts waiting (their plaintexts, roughly). */
        qint64 draftBytes() const { return draftBytes_; }

        /** @return Whether anything waits to go: kept entries or drafts. */
        bool hasWork() const { return !retained_.isEmpty() || !drafts_.isEmpty(); }

        /** @return Whether a frame is out. */
        bool inFlight() const { return !inflight_.isEmpty(); }

        /**
         * @brief The next frame: kept entries first, then drafts, sealed in order.
         * @param messagesEnabled Whether message entries go up whole; off, their stubs go.
         * @param maxEntries Most entries.
         * @param maxBytes Most bytes of sealed blobs; one entry always goes.
         * @param maxPins Most pins in all.
         * @return The frame's entries; empty when nothing waits or one is out.
         */
        QList<Out> takeFrame(bool messagesEnabled, int maxEntries, qint64 maxBytes, int maxPins);

        /**
         * @brief Settles the frame out with the server's answer, one result per entry.
         *
         * Results missing at the end count as the frame not having been
         * answered for those entries: they go again as they were.
         */
        Settled settle(const QList<Result>& results);

        /** @brief The frame out was not answered (connection lost, refused whole): it goes again as it was. */
        void requeueInFlight();

        /**
         * @brief Sends again, as its stub, an entry of this device's the server deleted (the switch went off).
         *
         * Readers that never read it get its link, and its counter is no hole for them.
         */
        void restub(const SyncEntry& entry, SyncCrypto::Kind kind, const QByteArray& plaintext);

        /** @brief Drops message drafts and kept message entries (the switch went off); stubs stay. */
        void dropMessageDrafts();

        QJsonObject toJson() const;
        static std::optional<SyncWriter> fromJson(const QString& deviceId, const QJsonObject& obj);

    private:
        static Out stubFor(const Out& out);
        static QJsonObject outJson(const Out& out);
        static std::optional<Out> outFromJson(const QJsonObject& obj);

        QString deviceId_;
        SyncEntry::Head head_;
        QList<Pending> drafts_;
        qint64 draftBytes_ = 0;
        QList<Out> retained_;     ///< Sealed already: they go again as they are, before any draft.
        QList<Out> inflight_;
    };

}
