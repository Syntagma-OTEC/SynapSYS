// SyncLogController: folding the log into snapshot pages (17d-2).
//
// One device at a time (the server's lease). The fold reads the log twice,
// page by page on a worker, and never holds more than a few pages of it:
//
//   pass 1  every entry and older snapshot page up to the end: items, edits
//           and deletions folded as they come (small), messages only noted
//           (where, how old, how large, which files), and every writer's
//           entries run through a chain of the fold's own;
//   then    what goes: messages deleted (their edits with them, the deletion
//           stays), every message when the switch went off here, the oldest
//           past the cap; their files are let go of;
//   pass 2  the log again up to where pass 1 stopped: each message kept is
//           written into pages as it comes (SyncSnapshot::Writer), then the
//           items, edits and deletions; each full page goes up at once.
//
// Then the commit, once every page is up and answered: the entries up to
// the last one pass 1 folded go, the pages stay. Page 0 carries the fold
// chain's heads, which stop at the first hole, and the runs read past holes,
// so readers keep every gap open; only a sealed switch-off record lets the
// fold close holes, up to the heads it names.
//
// Pass 1 ends before the first row it may not fold over: one that does not
// open or check (an SK this device lacks among them), one the older-SK rule
// refuses, one whose writer is on no list seen here (the list is asked for
// again), one that breaks its writer's chain. That row and everything after
// it stay in the log for the next fold. Two kinds no reader takes do not
// stop it: a row its writer wrote after its removal is dropped, and one
// stamped more than a day ahead is folded as its link only. Snapshot pages
// are judged by their SK and tag, not by who folded them: a writer removed
// since does not make its pages void.

#include "SyncLogController.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

#include <algorithm>

#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"

using synapsys::network::AccountKeys;
using synapsys::network::Hlc;
using synapsys::network::SyncChain;
using synapsys::network::SyncCrypto;
using synapsys::network::SyncEntry;
using synapsys::network::SyncFoldLimit;
using synapsys::network::SyncSnapshot;
namespace SyncKeys = synapsys::network::SyncKeys;
namespace SyncLink = synapsys::network::SyncLink;

namespace synapsys::controller {

namespace {
    using Kind = SyncCrypto::Kind;

    qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

    /** @brief Pages made and not yet up before pass 2 reads on. */
    constexpr int kReadyPages = 2;

    /** @brief A message key as the fold keeps it: 8 bytes of its hash. */
    quint64 keyHash(const QString& key) {
        const QByteArray h = SyncCrypto::hash(key.toUtf8());
        quint64 v = 0;
        for (int i = 0; i < 8; ++i) v = (v << 8) | static_cast<quint8>(h.at(i));
        return v;
    }

    /** @brief What @p bytes of records take as pages once sealed, roughly. */
    qint64 sealedEstimate(qint64 bytes) {
        const qint64 room = SyncCrypto::kMaxPlainBytes - 8192;
        if (bytes <= room) return SyncCrypto::sealedSize(static_cast<int>(bytes + 512));
        return (bytes + room - 1) / room * SyncCrypto::sealedSize(SyncCrypto::kMaxPlainBytes);
    }

    /** @brief The heads a switch-off record carries, as noteSysHistory() reads them. */
    QMap<QString, SyncEntry::Head> switchHeads(const QJsonValue& value) {
        QMap<QString, SyncEntry::Head> out;
        if (!value.isObject() || value.toObject().value("enabled").toBool(true)) return out;
        const QJsonObject heads = value.toObject().value("h").toObject();
        for (auto it = heads.begin(); it != heads.end() && out.size() < SyncChain::kMaxDevices; ++it) {
            const QJsonObject h = it.value().toObject();
            const double c = h.value("c").toDouble(-1);
            const QByteArray hash = QByteArray::fromBase64(h.value("h").toString().toLatin1());
            if (SyncEntry::isDeviceId(it.key()) && c >= 1 && c <= static_cast<double>(SyncEntry::kMaxCounter)
                && hash.size() == SyncEntry::kHashBytes)
                out.insert(it.key(), { static_cast<quint64>(c), hash });
        }
        return out;
    }
}

/** @brief One compaction's reading and folding; a worker has it while the controller waits. */
struct SyncLogController::FoldWork {
    struct Meta {
        qint64 seq = 0;          ///< The row (or snapshot page) that carries it.
        Hlc t;
        int bytes = 0;
    };

    struct Group {               ///< An older snapshot's pages, as pass 1 meets them.
        QString compactionId;
        QSet<int> seen;
        int count = 0;
        bool haveHead = false;
        QMap<QString, SyncEntry::Head> heads;
        QMap<QString, QList<SyncChain::Run>> runs;
    };

    /** @brief What a worker made of one page of pass 1. */
    struct Read1 {
        bool ok = false;
        bool stopped = false;                  ///< At a row it may not fold over: pass 1 ends.
        bool unknownWriter = false;
    };

    /** @brief What a worker made of one page of pass 2. */
    struct Read2 {
        QList<QByteArray> pages;               ///< Made, to go up.
        bool done = false;                     ///< The last page is among them.
        bool failed = false;
        QString error;
    };

    QString compactionId;
    bool dropAll = false;
    qint64 budget = 0;                         ///< Bytes the pages may take; 0 for no limit, < 0 from the cap.
    Gate gate;
    qint64 now = 0;

    // Pass 1.
    SyncFoldLimit limit;                       ///< Where it ends: before the first row it may not fold over.
    QMap<qint64, qint64> unreadable;           ///< Rows that do not open here, with when first met (the week's rule).
    quint32 heldSkv = 0;                       ///< The newest SK version held here (the week's rule).
    QSet<quint32> absentSkv;                   ///< SK versions a sibling holds none of either (the week's rule).
    qint64 cursor = 0;
    qint64 firstSeq = 0;
    qint64 lastSeq = 0;
    qint64 entryBytes = 0;
    SyncChain chain;
    SyncSnapshot::State state;                 ///< Items, edits and deletions.
    QHash<quint64, Meta> messages;             ///< Messages, by key hash.
    QHash<quint64, QStringList> files;         ///< Their files, for those that have any.
    Group group;

    // What goes.
    QSet<quint64> dropped;
    QStringList unpin;

    // Pass 2.
    int pass = 1;
    qint64 cursor2 = 0;
    std::unique_ptr<SyncSnapshot::Writer> writer;
    QSet<quint64> written;

    // The controller's, on its thread only.
    bool done = false;                         ///< Every page made.
    QList<QByteArray> ready;                   ///< Made, not yet up (the first one perhaps on its way).
    QList<qint64> pageSeqs;
    qint64 pageBytes = 0;
    int pages = 0;
};

void SyncLogController::maybeFold() {
    if (!online() || fold_ != FoldPhase::Idle) return;
    if (foldWanted_ || foldDropAll_) {
        if (nowMs() >= foldRetryAtMs_) startFold(foldDropAll_, foldBudget_);
        return;
    }
    if (logBytes_ > std::max(kFoldFloorBytes, 2 * snapBytes_)) startFold(false, 0);
}

void SyncLogController::startFold(bool dropAll, qint64 budgetBytes) {
    foldDropAll_ = foldDropAll_ || dropAll;
    if (budgetBytes != 0) foldBudget_ = budgetBytes;

    // Not before this device's switch-off record is in the log: it is what closes the holes.
    if (!online() || fold_ != FoldPhase::Idle || sysPending_) {
        foldWanted_ = true;
        return;
    }
    if (nowMs() < foldRetryAtMs_ && !foldDropAll_) return;

    if (!socketManager_->sendSyncFrame(MAGIC_SYNC_COMPACT_BEGIN, QJsonObject())) {
        foldWanted_ = true;
        return;
    }
    fold_ = FoldPhase::Beginning;
}

void SyncLogController::onFoldBegin(const QJsonObject& obj) {
    if (fold_ != FoldPhase::Beginning) return;
    const syncwire::CompactBeginAnswer answer = syncwire::parseCompactBegin(obj);

    // Another device folds now: it does it for everyone; a drop asked here is asked again later.
    if (!answer.refusal.error.isEmpty()) {
        abortFold(answer.refusal.error, std::max(answer.refusal.retryAfterSeconds, 60));
        return;
    }

    foldWork_ = std::make_shared<FoldWork>();
    foldWork_->compactionId = answer.compactionId;
    foldWork_->dropAll = foldDropAll_ || !enabled_;
    foldWork_->budget = foldBudget_;
    foldWork_->gate = gate_;
    foldWork_->unreadable = unreadable_;
    foldWork_->absentSkv = absentSkv_;
    {
        AccountKeys::Keys held = keys();
        foldWork_->heldSkv = held.isValid() ? held.version : 0;
        held.wipe();
    }
    foldWork_->now = nowMs();
    fold_ = FoldPhase::Reading;
    foldRead();
}

void SyncLogController::foldRead() {
    if ((fold_ != FoldPhase::Reading && fold_ != FoldPhase::Folding) || !foldWork_) return;
    if (readSlot_ != Slot::None || foldBusy_) return;   // after the reader's answer, or this one's page

    const qint64 after = foldWork_->pass == 1 ? foldWork_->cursor : foldWork_->cursor2;
    if (!socketManager_->sendSyncFrame(MAGIC_SYNC_READ, syncwire::readRequest(after))) {
        abortFold(QStringLiteral("not sent"), 60);
        return;
    }
    readSlot_ = Slot::Fold;
    foldBusy_ = true;
}

void SyncLogController::onFoldRead(const QJsonObject& obj) {
    foldBusy_ = false;
    if ((fold_ != FoldPhase::Reading && fold_ != FoldPhase::Folding) || !foldWork_) return;
    const syncwire::ReadAnswer answer = syncwire::parseReadAnswer(obj);
    if (!answer.refusal.error.isEmpty()) {
        abortFold(answer.refusal.error, std::max(answer.refusal.retryAfterSeconds, 60));
        return;
    }

    const auto work = foldWork_;
    const auto cancel = cancel_;
    const QList<syncwire::ReadEntry> rows = answer.entries;
    const QHash<quint32, QList<QByteArray>> sks = sksFor(rows);
    const QByteArray server = serverKey();
    const QString user = ownUserId();
    const qint64 upto = answer.upto;
    const bool more = answer.more && (!rows.isEmpty() || upto > (work->pass == 1 ? work->cursor : work->cursor2));
    foldBusy_ = true;

    // Pass 1: fold what is small, note the messages, run the chains; stop before a row that does not count.
    if (work->pass == 1) {
        runWorker<FoldWork::Read1>([work, cancel, rows, sks, server, user, upto] {
            FoldWork::Read1 out;
            const auto finish = [&sks, &out](bool ok) {
                wipeSks(sks);
                out.ok = ok;
                return out;
            };
            for (const syncwire::ReadEntry& row : rows) {
                if (cancel->load()) return finish(false);
                Opened o = openRow(row, sks.value(row.skv), server, user);

                // What it is: a page by its SK and tag alone; an entry by its writer, its SK, its clock, its link;
                // an entry under an SK no device holds, unread here for a week, goes (17d-3).
                Gate::Verdict v = Gate::Verdict::Refused;
                if (o.rejected && o.unopened) {
                    if (Gate::goesStale(row.kind == Kind::SnapshotPage, o.missingSk, row.skv, work->heldSkv,
                                        work->absentSkv.contains(row.skv), work->unreadable.value(row.seq, 0), work->now))
                        v = Gate::Verdict::Stale;
                } else if (!o.rejected && o.page) {
                    v = work->gate.judgePage(o.device, o.seq, o.skv);
                } else if (!o.rejected && o.entry) {
                    v = work->gate.judge(o.device, o.seq, o.skv, &o.entry->hlc, work->now);
                }
                SyncChain::Result linked = SyncChain::Result::Applied;
                const bool chained = v == Gate::Verdict::Counts || v == Gate::Verdict::Ahead;
                if (chained && o.entry && !work->gate.removedAt.contains(o.entry->device)) {
                    // After rows of its writer folded over as unreadable, a gap: it stays, for every reader to see.
                    linked = work->chain.apply(o.entry->device, o.entry->counter, o.entry->prev, o.link);
                    if (linked == SyncChain::Result::Rejected) v = Gate::Verdict::Refused;
                }

                // Not foldable: it and everything after it stay in the log.
                if (!work->limit.take(row.seq, v)) {
                    out.stopped = true;
                    out.unknownWriter = work->limit.unknownWriter();
                    return finish(true);
                }
                work->cursor = std::max(work->cursor, row.seq);
                if (work->firstSeq == 0) work->firstSeq = row.seq;
                work->lastSeq = std::max(work->lastSeq, row.seq);
                work->entryBytes += o.blobBytes;

                // A removed writer's late row goes with the fold; one stamped ahead leaves only its link (above);
                // an unreadable one leaves nothing, and its writer's chain a hole.
                if (v == Gate::Verdict::Removed || v == Gate::Verdict::Ahead || v == Gate::Verdict::Stale) continue;

                // An older snapshot's page: its records now, its heads once all its pages were met.
                if (o.page) {
                    const SyncSnapshot::Page& page = *o.page;
                    FoldWork::Group& g = work->group;
                    if (g.compactionId != page.compactionId) g = FoldWork::Group{ page.compactionId, {}, 0, false, {}, {} };
                    for (const auto& [key, record] : page.records) {
                        if (SyncKeys::family(key) == SyncKeys::Family::Msg) {
                            const quint64 h = keyHash(key);
                            if (work->messages.contains(h)) continue;
                            work->messages.insert(h, { row.seq, record.t, static_cast<int>(key.size() + 64) });
                            const QStringList files = pinsOf(record.value.toObject().value("body").toString());
                            if (!files.isEmpty()) work->files.insert(h, files);
                            work->messages[h].bytes += static_cast<int>(record.value.toObject().value("body").toString().size());
                            continue;
                        }
                        if (key == SyncKeys::sys(QStringLiteral("history")))
                            work->chain.adoptSnapshotHeads(switchHeads(record.value));
                        SyncSnapshot::put(work->state, key, record);
                    }
                    g.seen.insert(page.index);
                    if (page.index == 0) {
                        g.haveHead = true;
                        g.heads = page.heads;
                        g.runs = page.runs;
                    }
                    if (page.count > 0) g.count = page.count;
                    if (g.haveHead && g.count > 0 && g.seen.size() == g.count) work->chain.adoptSnapshot(g.heads, g.runs);
                    continue;
                }

                // An entry read before (by its counter), or a link only: nothing more to fold.
                const SyncEntry& e = *o.entry;
                if (linked == SyncChain::Result::Duplicate || o.kind == Kind::Tombstone) continue;

                if (SyncKeys::family(e.key) == SyncKeys::Family::Msg) {
                    const quint64 h = keyHash(e.key);
                    if (work->messages.contains(h)) continue;
                    work->messages.insert(h, { row.seq, e.hlc, static_cast<int>(o.plaintext.size()) });
                    const QStringList files = pinsOf(e.value.toObject().value("body").toString());
                    if (!files.isEmpty()) work->files.insert(h, files);
                    continue;
                }

                // The switch-off record: the holes up to its heads were the server's deletion.
                if (e.key == SyncKeys::sys(QStringLiteral("history"))) work->chain.adoptSnapshotHeads(switchHeads(e.value));
                SyncSnapshot::put(work->state, e.key, { e.hlc, e.value });
            }

            // Rows the server looked at and left out (they did not unseal there) are no one's.
            work->cursor = std::max(work->cursor, upto);
            return finish(true);
        }, [this, more](FoldWork::Read1 result) {
            foldBusy_ = false;
            if (fold_ != FoldPhase::Reading) return;
            if (!result.ok) {
                abortFold(QStringLiteral("stopped"));
                return;
            }

            // A writer on no list seen here: the list may be newer; the next fold sees it.
            if (result.unknownWriter && refreshDevices_) refreshDevices_();
            if (more && !result.stopped) foldRead();
            else finishFoldRead();
        });
        return;
    }

    // Pass 2: the messages kept, into pages as they come; at the end, the rest.
    runWorker<FoldWork::Read2>([work, cancel, rows, sks, server, user, more, upto] {
        FoldWork::Read2 out;
        const auto finish = [&sks, &work, &out](bool broken) {
            wipeSks(sks);
            out.pages = work->writer->takePages();
            out.failed = broken || work->writer->failed();
            if (out.failed) out.done = false;
            out.error = work->writer->error();
            return out;
        };
        SyncSnapshot::Writer& writer = *work->writer;
        bool failed = false;
        const auto take = [&](const QString& key, const SyncSnapshot::Record& record, qint64 seq) {
            const quint64 h = keyHash(key);
            const auto meta = work->messages.constFind(h);
            if (meta == work->messages.constEnd() || meta->seq != seq || work->dropped.contains(h) || work->written.contains(h))
                return;
            work->written.insert(h);
            if (!writer.add(key, record)) failed = true;
        };

        bool end = !more;
        bool past = false;
        for (const syncwire::ReadEntry& row : rows) {
            if (cancel->load() || failed) return finish(true);
            if (row.seq > work->lastSeq) {
                end = past = true;
                break;
            }
            work->cursor2 = std::max(work->cursor2, row.seq);
            if (row.kind != Kind::Message && row.kind != Kind::SnapshotPage) continue;

            const Opened o = openRow(row, sks.value(row.skv), server, user);
            if (o.rejected) continue;
            if (o.page) {
                for (const auto& [key, record] : o.page->records)
                    if (SyncKeys::family(key) == SyncKeys::Family::Msg) take(key, record, row.seq);
            } else if (o.entry && SyncKeys::family(o.entry->key) == SyncKeys::Family::Msg) {
                take(o.entry->key, { o.entry->hlc, o.entry->value }, row.seq);
            }
        }

        // As far as the server looked, rows it left out included.
        if (!past) work->cursor2 = std::max(work->cursor2, upto);
        if (work->cursor2 >= work->lastSeq) end = true;

        // Read to where pass 1 stopped: items, then edits, then deletions, and the last page.
        if (end && !failed) {
            QStringList ranks[4];
            for (auto it = work->state.records.constBegin(); it != work->state.records.constEnd(); ++it)
                ranks[SyncSnapshot::foldRank(it.key())].append(it.key());
            for (int r = 1; r < 4 && !failed; ++r)
                for (const QString& key : ranks[r])
                    if (!writer.add(key, work->state.records.value(key))) {
                        failed = true;
                        break;
                    }
            if (!failed && writer.finish()) out.done = true;
            else failed = true;
        }
        return finish(failed);
    }, [this](FoldWork::Read2 result) {
        foldBusy_ = false;
        if (fold_ != FoldPhase::Folding || !foldWork_) return;
        if (result.failed) {
            qWarning() << "Sync: the log could not be folded:" << result.error;
            abortFold(QStringLiteral("fold failed"), 600);
            return;
        }

        // Only here, on this thread: what foldStep() decides the commit by.
        foldWork_->ready += result.pages;
        foldWork_->pages += static_cast<int>(result.pages.size());
        if (result.done) foldWork_->done = true;
        foldStep();
    });
}

void SyncLogController::finishFoldRead() {
    // Nothing before the first row that may not be folded over: later, once it counts (or never).
    if (!foldWork_ || foldWork_->lastSeq == 0) {
        if (foldWork_ && foldWork_->limit.stopped()) {
            abortFold(QStringLiteral("the first row does not count here yet"), 600);
            return;
        }
        abortFold(QStringLiteral("nothing to fold"));
        foldWanted_ = foldDropAll_ = false;
        return;
    }
    if (foldWork_->limit.stopped())
        qInfo() << "Sync: folding up to seq" << foldWork_->lastSeq << "; the row at" << foldWork_->limit.stoppedAt() << "stays";
    if (foldWork_->limit.dropped() > 0)
        qInfo() << "Sync: the fold drops" << foldWork_->limit.dropped() << "rows written by devices after their removal";
    if (foldWork_->limit.ahead() > 0)
        qInfo() << "Sync: the fold keeps only the links of" << foldWork_->limit.ahead() << "rows stamped too far ahead";

    // Rows under an SK no device holds, unreadable for a week: folded over, content and link gone; their
    // writers' chains keep the holes.
    if (foldWork_->limit.stale() > 0)
        qInfo() << "Sync: the fold goes over" << foldWork_->limit.stale()
                << "rows under a sync key no device holds; their content is gone, and the gap stays";

    // Past the cap: the pages may take what the cap leaves under 90 % once the pinned files are counted.
    if (foldWork_->budget < 0) {
        const qint64 pinned = std::max<qint64>(0, used_ - foldWork_->entryBytes);
        foldWork_->budget = cap_ > 0 ? std::max<qint64>(1, cap_ * 9 / 10 - pinned) : 0;
    }

    fold_ = FoldPhase::Folding;
    foldBusy_ = true;
    const auto work = foldWork_;
    const auto cancel = cancel_;
    runWorker<bool>([work, cancel] {
        SyncSnapshot::State& state = work->state;

        // Deleted messages go with their edits; when the switch went off, every message and edit.
        QSet<quint64> deleted;
        for (auto it = state.records.constBegin(); it != state.records.constEnd(); ++it)
            if (SyncKeys::family(it.key()) == SyncKeys::Family::Del) deleted.insert(keyHash(SyncSnapshot::messageKeyOf(it.key())));
        for (auto it = work->messages.constBegin(); it != work->messages.constEnd(); ++it)
            if (work->dropAll || deleted.contains(it.key())) work->dropped.insert(it.key());

        // Past the budget: the oldest messages kept so far, until the pages fit.
        if (!work->dropAll && work->budget > 0) {
            qint64 bytes = 0;
            for (auto it = state.records.constBegin(); it != state.records.constEnd(); ++it)
                bytes += it.key().size() + 64 + QJsonDocument(QJsonArray{ it->value }).toJson(QJsonDocument::Compact).size();
            QList<QPair<Hlc, quint64>> byAge;
            for (auto it = work->messages.constBegin(); it != work->messages.constEnd(); ++it) {
                if (cancel->load()) return false;
                if (work->dropped.contains(it.key())) continue;
                bytes += it->bytes;
                byAge.append({ it->t, it.key() });
            }
            std::sort(byAge.begin(), byAge.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& [t, h] : byAge) {
                if (sealedEstimate(bytes) <= work->budget) break;
                work->dropped.insert(h);
                bytes -= work->messages.value(h).bytes;
            }
        }

        // Their edits go too; their files are let go of.
        for (auto it = state.records.begin(); it != state.records.end();) {
            if (SyncKeys::family(it.key()) == SyncKeys::Family::Edit
                && (work->dropAll || work->dropped.contains(keyHash(SyncSnapshot::messageKeyOf(it.key())))))
                it = state.records.erase(it);
            else
                ++it;
        }
        QSet<QString> unpin;
        for (const quint64 h : work->dropped)
            for (const QString& id : work->files.value(h)) unpin.insert(id);
        work->unpin = QStringList(unpin.cbegin(), unpin.cend());

        // Page 0: the fold chain's heads (hole-free) and runs, but no removed device's; the busiest 64.
        SyncSnapshot::State head;
        head.compactionId = work->compactionId;
        head.fromSeq = static_cast<quint64>(work->firstSeq);
        head.uptoSeq = static_cast<quint64>(work->lastSeq);
        head.heads = work->chain.heads();
        for (const QString& device : work->chain.devices()) {
            const QList<SyncChain::Run> runs = work->chain.runs(device);
            if (!runs.isEmpty()) head.runs.insert(device, runs);
        }
        for (auto it = work->gate.removedAt.constBegin(); it != work->gate.removedAt.constEnd(); ++it) {
            head.heads.remove(it.key());
            head.runs.remove(it.key());
        }
        while (head.heads.size() > SyncSnapshot::kMaxHeads) {
            auto lowest = head.heads.begin();
            for (auto it = head.heads.begin(); it != head.heads.end(); ++it)
                if (it->c < lowest->c) lowest = it;
            head.runs.remove(lowest.key());
            head.heads.erase(lowest);
        }
        work->writer = std::make_unique<SyncSnapshot::Writer>(head);
        work->pass = 2;
        return !work->writer->failed();
    }, [this](bool ok) {
        foldBusy_ = false;
        if (fold_ != FoldPhase::Folding) return;
        if (!ok) {
            abortFold(QStringLiteral("fold failed"), 600);
            return;
        }
        foldStep();
    });
}

void SyncLogController::foldStep() {
    // Not while a page of the log is out or folding in: what it makes is not counted yet.
    if (fold_ != FoldPhase::Folding || !foldWork_ || foldWork_->pass != 2 || !online() || foldBusy_) return;
    FoldWork& work = *foldWork_;

    // A page made goes up first, one per frame.
    if (!work.ready.isEmpty()) {
        if (appendSlot_ != Slot::None) return;
        AccountKeys::Keys k = keys();
        if (!k.isValid()) {
            abortFold(QStringLiteral("no keys"), 600);
            return;
        }
        const int i = static_cast<int>(work.pageSeqs.size());
        syncwire::AppendEntry e;
        e.skv = k.version;
        e.tag = SyncCrypto::tag(SyncCrypto::tagKey(k.sk), SyncLink::pageTagKey(work.compactionId, i));
        e.kind = Kind::SnapshotPage;
        e.compactionId = work.compactionId;
        e.blob = SyncCrypto::seal(k.sk, { serverKey(), ownUserId(), k.version, e.tag, Kind::SnapshotPage }, work.ready.first());
        k.wipe();
        if (e.blob.isEmpty() || !socketManager_->sendSyncFrame(MAGIC_SYNC_APPEND, syncwire::appendRequest({ e }))) {
            abortFold(QStringLiteral("page not sent"), 60);
            return;
        }
        appendSlot_ = Slot::Fold;
        return;
    }

    // Every page made, up and answered: the commit replaces what they fold.
    if (work.done) {
        if (appendSlot_ == Slot::Fold) return;
        if (work.pageSeqs.size() != work.pages) {
            abortFold(QStringLiteral("a page is missing"), 600);
            return;
        }
        if (!socketManager_->sendSyncFrame(MAGIC_SYNC_COMPACT_COMMIT,
                                           syncwire::compactCommitRequest(work.compactionId, work.lastSeq, work.pageSeqs,
                                                                          work.unpin))) {
            abortFold(QStringLiteral("not sent"), 60);
            return;
        }
        fold_ = FoldPhase::Committing;
        return;
    }

    // Else the log again, while few pages wait.
    if (work.ready.size() < kReadyPages) foldRead();
}

void SyncLogController::onFoldAppend(const QJsonObject& obj) {
    if (fold_ != FoldPhase::Folding || !foldWork_) return;
    const syncwire::AppendAnswer answer = syncwire::parseAppendAnswer(obj);
    if (!answer.refusal.error.isEmpty()) {
        abortFold(answer.refusal.error, std::max(answer.refusal.retryAfterSeconds, 60));
        return;
    }
    if (answer.results.isEmpty() || answer.results.first().seq == 0) {
        abortFold(answer.results.isEmpty() ? QStringLiteral("no result") : answer.results.first().error, 600);
        return;
    }
    foldWork_->pageSeqs << answer.results.first().seq;
    foldWork_->pageBytes += SyncCrypto::sealedSize(foldWork_->ready.first().size());
    foldWork_->ready.removeFirst();
}

void SyncLogController::onFoldCommit(const QJsonObject& obj) {
    if (fold_ != FoldPhase::Committing || !foldWork_) return;
    const syncwire::StateAnswer answer = syncwire::parseStateAnswer(obj);
    if (!answer.refusal.error.isEmpty()) {
        abortFold(answer.refusal.error, 600);
        return;
    }

    snapBytes_ = foldWork_->pageBytes;
    logBytes_ = snapBytes_;
    qInfo() << "Sync: the log was folded into" << foldWork_->pageSeqs.size() << "pages";
    fold_ = FoldPhase::Idle;
    foldWork_.reset();
    foldWanted_ = foldDropAll_ = false;
    foldBudget_ = 0;
    setKnown(answer.used, answer.cap, answer.enabled);
    scheduleSave();

    // The pages are read back as any device reads them (past the log's end, where the commit put them).
    read();
    pump();
}

void SyncLogController::abortFold(const QString& why, int retryAfterSeconds) {
    if (fold_ == FoldPhase::Idle) return;
    qInfo() << "Sync: folding stopped:" << why;
    fold_ = FoldPhase::Idle;
    foldWork_.reset();
    foldBusy_ = false;
    if (retryAfterSeconds > 0) {
        foldRetryAtMs_ = nowMs() + retryAfterSeconds * 1000LL;
        if (foldWanted_ || foldDropAll_) retryTimer_->start(retryAfterSeconds * 1000);
    }
    if (readAgain_) QTimer::singleShot(0, this, [this] { read(); });
    pump();
}

} // namespace synapsys::controller
