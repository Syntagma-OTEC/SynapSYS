/**
 * @file SyncSnapshot.h
 * @brief Folds the sync log into snapshot pages, and back (linked devices, 17d-2).
 * @author SashexSRB
 *
 * Compaction replaces the log up to a seq by snapshot pages (kind 3): the
 * current state of every item (last writer wins, deletions kept as null so
 * they still beat older writes) and every message record still present.
 * Pages are not entries of any device's chain: they carry no counter; page 0
 * carries every device's head at fold time and the runs it read past holes
 * instead, and readers continue each chain from there
 * (SyncChain::adoptSnapshot()), the holes staying open.
 *
 * A page's plaintext is compact JSON, at most SyncCrypto::kMaxPlainBytes so
 * it pads to a bucket of at most 1 MiB when sealed:
 *
 *   {v: 2, c: compaction id, i: index, r: [[key, ms, n, d, value], ...],
 *    page 0 only: h: {deviceId: {c, h: b64, r?: [[from, to, b64 first p, b64 last hash]]}},
 *                 f: first folded seq, u: last folded seq,
 *    the last page only: n: page count}
 *
 * The count is on the last page only, so a folding device writes its pages
 * as it reads the log, holding one page at a time (Writer). Records are an
 * item key, its Hlc as ms, n, d, and its value (null for a deletion). Message
 * records come first, oldest first, then items, then edits, then deletions:
 * a reader applying page after page meets a message before its edit.
 *
 * A message deleted (its del record held) goes from the fold with its edit;
 * the deletion stays, so no copy elsewhere brings the message back. Under
 * the cap, dropOldestMessages() removes whole messages, oldest first.
 */

#pragma once

#include "SyncChain.h"
#include "SyncEntry.h"

#include <QByteArray>
#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>

namespace synapsys::network {

    /**
     * @class SyncSnapshot
     * @brief Fold, unfold and trim of a compaction's state; stateless but for the page Writer.
     */
    class SyncSnapshot {
    public:
        /** @brief Version in every page. */
        static constexpr int kVersion = 2;

        /** @brief Most pages one snapshot may have. */
        static constexpr int kMaxPages = 16384;

        /** @brief Most device heads page 0 carries. */
        static constexpr int kMaxHeads = 64;

        /** @brief Most runs page 0 carries in all; past it holes look wider than they are (never narrower). */
        static constexpr int kMaxRuns = 1024;

        using Run = SyncChain::Run;

        /**
         * @struct Record
         * @brief An item's last write: its clock and value (null: deleted).
         */
        struct Record {
            Hlc t;
            QJsonValue value;
        };

        /**
         * @struct State
         * @brief What a snapshot holds.
         */
        struct State {
            QMap<QString, Record> records;           ///< By item key (SyncKeys).
            QMap<QString, SyncEntry::Head> heads;    ///< Every writing device's hole-free head at fold time.
            QMap<QString, QList<Run>> runs;          ///< Entries read past holes, per device.
            quint64 fromSeq = 0;                     ///< First seq folded.
            quint64 uptoSeq = 0;                     ///< Last seq folded (SYNC_COMPACT_COMMIT uptoSeq).
            QString compactionId;                    ///< The server's id of the compaction (32 hex).
        };

        /**
         * @struct Page
         * @brief One page as read: which it is, and its records in page order.
         */
        struct Page {
            QString compactionId;
            int index = -1;
            int count = 0;                                   ///< The last page's n; 0 on the others.
            QMap<QString, SyncEntry::Head> heads;            ///< Page 0.
            QMap<QString, QList<Run>> runs;                  ///< Page 0.
            quint64 fromSeq = 0;                             ///< Page 0.
            quint64 uptoSeq = 0;                             ///< Page 0.
            QList<QPair<QString, Record>> records;
        };

        /**
         * @class Writer
         * @brief Records in, pages out, one page held at a time.
         *
         * Page 0's heads and runs and the compaction id come at the start;
         * add() takes records in the order they go, takePages() hands the
         * pages that are full, finish() the last one (it carries the count).
         */
        class Writer {
        public:
            /** @param head The compaction id, heads, runs and seq range; its records are not used. */
            explicit Writer(const State& head);

            /** @brief Adds a record. @return false (and failed()) when it does not fit a page or is malformed. */
            bool add(const QString& key, const Record& record);

            /** @return The pages made full since the last call, in order. */
            QList<QByteArray> takePages();

            /** @brief Closes the last page. @return false when the writer failed before. */
            bool finish();

            /** @return Pages made so far (taken or not). */
            int pagesMade() const { return made_; }

            /** @return Bytes of the pages waiting to be taken. */
            qint64 readyBytes() const;

            bool failed() const { return !error_.isEmpty(); }
            QString error() const { return error_; }

        private:
            QByteArray header(int index, bool last) const;
            void closePage(bool last);

            State head_;
            QByteArray firstHeader_;
            qint64 firstRoom_ = 0;
            qint64 otherRoom_ = 0;
            QList<QByteArray> current_;
            qint64 used_ = 0;
            int made_ = 0;
            bool finished_ = false;
            QList<QByteArray> ready_;
            QString error_;
        };

        /**
         * @brief Puts a write into a state when it is later than what is there (last writer wins).
         * @return Whether it was taken.
         */
        static bool put(State& state, const QString& key, const Record& record);

        /** @return Where a key goes in the fold: 0 messages, 1 items, 2 edits, 3 deletions. */
        static int foldRank(const QString& key);

        /**
         * @brief Folds a state into page plaintexts, each at most SyncCrypto::kMaxPlainBytes.
         * @param error Set to why, when it fails.
         * @return The pages in order (at least one); nothing when a key or clock is malformed, a single
         *         record does not fit a page, there are too many heads, or more than kMaxPages pages.
         */
        static std::optional<QList<QByteArray>> fold(const State& state, QString* error = nullptr);

        /** @brief Reads one page. @return It, or nothing when anything is off. */
        static std::optional<Page> readPage(const QByteArray& bytes, QString* error = nullptr);

        /**
         * @brief Reads pages back into a state.
         * @param pages The page plaintexts (opened), in any order.
         * @param error Set to why, when it fails.
         * @return The state; nothing when a page is malformed, one is missing or twice, the ids or counts disagree.
         */
        static std::optional<State> unfold(const QList<QByteArray>& pages, QString* error = nullptr);

        /** @return What @p pages take on the server once sealed: Σ SyncCrypto::sealedSize(). */
        static qint64 sealedBytes(const QList<QByteArray>& pages);

        /** @return The message key ("msg:<peer>:<id>") an edit or deletion key names; empty for any other. */
        static QString messageKeyOf(const QString& key);

        /**
         * @brief Drops every message whose deletion the state holds, with its edit; the deletion stays.
         * @return The msg keys dropped.
         */
        static QStringList dropDeleted(State& state);

        /**
         * @brief Drops whole messages, oldest first, until the folded pages fit @p budgetBytes sealed.
         *
         * A message is its msg and edit records together (a deletion stays);
         * its age is its msg record's clock (or its edit's when the msg is
         * gone). Items are never dropped, so the result may still be over.
         *
         * @return The keys dropped (for unpinning their attachments), oldest message first.
         */
        static QStringList dropOldestMessages(State& state, qint64 budgetBytes);
    };

}
