/**
 * @file SyncChain.h
 * @brief Per writing device, how far its entries have been read, and what is missing (linked devices, 17d-2).
 * @author SashexSRB
 *
 * Every device numbers its own entries from 1 and links each to the one
 * before (SyncEntry p = hash of the previous plaintext). A reader keeps, per
 * writing device:
 *
 *   head      the last counter read without a hole, and that entry's hash
 *   runs      entries read past a hole, as contiguous runs {from, to, the
 *             first one's p, the last one's hash}: a run needs no more, since
 *             each entry in it was checked against the one before on arrival
 *   heard     the head the device itself said it has (sync-head control,
 *             catch-up hello), when beyond everything read
 *
 * An entry is in order (c = head + 1, p = head's hash: Applied), already read
 * (Duplicate), past a hole (Gap: kept in a run, the hole stays open), or does
 * not fit the entries around it (Rejected: its p or hash breaks the chain).
 * Applied and Gap entries are applied to the stores: last writer wins makes
 * the order of application irrelevant.
 *
 * The missing counters of a device are the holes between head and its runs,
 * and from the last one read up to heard (a withheld tail). They close when
 * the entries arrive or a snapshot covers them (adoptSnapshotHeads(): page 0
 * of a snapshot carries every device's head at fold time).
 *
 * Kept in the sealed sync_state file as toJson():
 *   {v: 1, devices: {deviceId: {c, h, r?: [[from, to, firstPrev, lastHash]], a?: [c, h], f?: true}}}
 * with hashes in base64.
 */

#pragma once

#include "SyncEntry.h"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>

namespace synapsys::network {

    /**
     * @class SyncChain
     * @brief Heads, runs and gaps of every writing device the reader has heard of.
     */
    class SyncChain {
    public:
        using Head = SyncEntry::Head;

        /** @brief Version of toJson(). */
        static constexpr int kVersion = 1;

        /** @brief Most runs kept per device; entries past further holes count as gaps without being kept. */
        static constexpr int kMaxRuns = 4096;

        /** @brief Most devices kept (removed devices stay until forget()). */
        static constexpr int kMaxDevices = 64;

        /** @brief What apply() made of an entry. */
        enum class Result {
            Applied,    ///< In order: the head moved on (and over any runs that now connect).
            Duplicate,  ///< Read before; skip it.
            Gap,        ///< Past a hole: kept; apply it, and the hole stays open.
            Rejected    ///< Does not fit the chain (or is malformed); skip it.
        };

        /**
         * @struct Range
         * @brief Missing counters of one device, both ends included.
         */
        struct Range {
            quint64 from = 0;
            quint64 to = 0;

            bool operator==(const Range& o) const { return from == o.from && to == o.to; }
        };

        /**
         * @struct Run
         * @brief Entries of one device read past a hole: counters from..to, the first one's p, the last one's hash.
         */
        struct Run {
            quint64 from = 0;
            quint64 to = 0;
            QByteArray firstPrev;
            QByteArray lastHash;

            bool operator==(const Run& o) const {
                return from == o.from && to == o.to && firstPrev == o.firstPrev && lastHash == o.lastHash;
            }
        };

        /**
         * @brief Takes one entry by its counter, p and hash.
         * @param device The writing device (the entry's d).
         * @param counter Its c, from 1.
         * @param prev Its p (32 bytes).
         * @param hash SyncEntry::hash() of its plaintext (32 bytes).
         */
        Result apply(const QString& device, quint64 counter, const QByteArray& prev, const QByteArray& hash);

        /** @brief apply() for a parsed entry and the plaintext it was parsed from. */
        Result apply(const SyncEntry& entry, const QByteArray& plaintext);

        /** @return Where @p device's chain stands; {0, empty} for one never read. */
        Head head(const QString& device) const;

        /** @return Every device's head. */
        QMap<QString, Head> heads() const;

        /**
         * @return The highest counter of @p device read, past holes too, and that entry's hash: its
         *         head, or the end of its last run when that is further.
         */
        Head highest(const QString& device) const;

        /**
         * @brief The missing counters of @p device, lowest first.
         * @return The holes between its head and its runs, and up to the head it was heard to have.
         */
        QList<Range> missing(const QString& device) const;

        /** @return Every device with missing counters, and those counters. */
        QMap<QString, QList<Range>> gaps() const;

        /** @return Whether any device has missing counters (the banner shows while this is true). */
        bool hasGaps() const;

        /**
         * @brief A head a device said it has (sync-head control, catch-up hello).
         *
         * Beyond everything read: what is missing up to it is a gap (a
         * withheld tail). At the head already read but with another hash:
         * the device is marked forked().
         *
         * @return Whether the gaps changed.
         */
        bool learnHead(const QString& device, const Head& heard);

        /** @brief learnHead() for each of @p heard. @return Whether the gaps changed. */
        bool learnHeads(const QMap<QString, Head>& heard);

        /**
         * @brief The heads of snapshot page 0: every device continues from there.
         *
         * A device's head moves up to the snapshot's (never down); runs it
         * covers go, a run right after it joins when its p matches, and the
         * holes below it close.
         *
         * @return Whether anything changed.
         */
        bool adoptSnapshotHeads(const QMap<QString, Head>& snapshotHeads);

        /**
         * @brief A snapshot's heads and the runs it read past holes (page 0 carries both).
         *
         * The heads as adoptSnapshotHeads(); then each run the reader does
         * not hold yet is kept as read, so the holes between stay open: a
         * snapshot vouches for what it folded, never for what it lacked.
         *
         * @return Whether anything changed.
         */
        bool adoptSnapshot(const QMap<QString, Head>& snapshotHeads, const QMap<QString, QList<Run>>& snapshotRuns);

        /** @return The runs of @p device read past holes, lowest first. */
        QList<Run> runs(const QString& device) const;

        /** @return Every device the chain knows, with or without a head. */
        QStringList devices() const { return chains_.keys(); }

        /**
         * @brief What a peer lacks of what this reader has, by the peer's heads.
         * @return Per device, the counters after the peer's head up to this head (for catch-up).
         */
        QMap<QString, Range> aheadOf(const QMap<QString, Head>& peerHeads) const;

        /** @return Whether an entry of @p device broke the chain at a head it was heard to have. */
        bool forked(const QString& device) const;

        /** @brief Drops a device (removed from the account): its gaps go with it. */
        void forget(const QString& device);

        /** @return The state for the sync_state file. */
        QJsonObject toJson() const;

        /** @return It, read strictly; nothing when anything is off. */
        static std::optional<SyncChain> fromJson(const QJsonObject& obj);

    private:
        struct Chain {
            Head head;
            QList<Run> runs;   ///< Sorted, disjoint, every one past head + 1.
            Head heard;        ///< {0, empty} unless heard beyond everything read.
            bool forked = false;
        };

        static void connectRuns(Chain& chain);
        static void settleHeard(Chain& chain);
        static quint64 lastKnown(const Chain& chain);

        QMap<QString, Chain> chains_;
    };

}
