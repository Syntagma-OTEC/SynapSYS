/**
 * @file SyncLogController.h
 * @brief The account's sync log on this device: what it writes, what it reads, and what it hands a sibling (17d-2).
 * @author SashexSRB
 *
 * Every linked device appends sealed entries to the account's log on the
 * server and reads what the others appended:
 *
 *   items      settings and state (read positions, saved messages, notes,
 *              favourites, notification settings, DM pins, verified flags,
 *              history agreements, device names): always; last writer wins.
 *   messages   the history of conversations both sides keep, while the
 *              switch "Keep a sealed history on the server" is on; the
 *              files they carry stay on the server, pinned.
 *
 * Writing: a store's change (told, or found by a scan every minute) becomes
 * a draft; drafts are sealed into frames one at a time (SyncWriter), each
 * linked to this device's previous entry. Reading: on a linked hello, on
 * MAGIC_SYNC_APPENDED and every five minutes, page by page; entries open on
 * a worker and are applied in slices on this thread, never long enough to
 * stall the window. Per writing device a chain (SyncChain) says what is
 * missing; a gap shows as a banner in every kept conversation and a line in
 * the Devices card. Only the sealed switch-off record (sys:history, written
 * by the device that turned the switch off, with the heads it had read)
 * closes the holes the server's deletion left, and only up to those heads.
 *
 * Writers: an entry counts only when its device was on a verified list of
 * the account's own devices, was not removed before the entry's seq, and,
 * past a new SK, is still listed if it seals under the older one; nothing
 * stamped more than a day ahead is taken (its link is, so it leaves no
 * hole). Snapshot pages count by their SK and tag, whoever folded them. A
 * fold never replaces a row it did not take: it stops right before it.
 *
 * A device back after more than ten minutes first asks a sibling online for
 * what it missed (SYNC_PEER_*, SyncPeer), then reads the log. Each device
 * folds the log into snapshot pages when it grows past twice the last
 * snapshot (and 32 MiB), or when the server says it is full; the reading and
 * folding run on a worker.
 *
 * What it keeps: sync_state_<account>.json (the applied cursor, chains, the
 * writer's queue, the item ledger, the devices ever listed) and
 * sync_cache_<account>.json (recent entries for a sibling), both sealed
 * under the master key, read and written on a worker, neither in a link
 * transfer.
 */

#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <optional>

#include "src/controllers/SyncWire.h"
#include "src/network/AccountKeys.h"
#include "src/network/SyncAdapters.h"
#include "src/network/SyncChain.h"
#include "src/network/SyncItems.h"
#include "src/network/SyncPeer.h"
#include "src/network/SyncSnapshot.h"

class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

class MessageController;

class SyncLogController : public QObject {
    Q_OBJECT

public:
    /** @brief A message entry as the conversations take it. */
    struct Message {
        QString id;
        bool own = false;
        QString body;
        qint64 timestampMs = 0;
    };

    /** @brief How the controller reaches the conversations, without knowing their controllers. */
    struct MessageHooks {
        std::function<int(const QString& peer, const QList<Message>&)> adopt;        ///< Adds the ones absent.
        std::function<bool(const QString& peer, const QString& id, const QString& body)> edit;
        std::function<bool(const QString& peer, const QString& id)> removal;
        std::function<bool(const QString& peer)> keptBoth;                           ///< History kept on both sides.
        std::function<QStringList()> keptPeers;                                      ///< Every such conversation.
    };

    /** @brief Another device of the account, for a catch-up. */
    struct Sibling {
        QString deviceId;
        qint64 lastActiveMs = 0;
    };

    /** @brief Away longer than this, a device asks a sibling before it reads the log. */
    static constexpr qint64 kCatchUpAfterMs = 10LL * 60 * 1000;

    /** @brief How often the log is read while connected, besides on a push. */
    static constexpr int kReadEveryMs = 5 * 60 * 1000;

    /** @brief How often every store is compared with the ledger. */
    static constexpr int kScanEveryMs = 60 * 1000;

    /** @brief A head goes to the other devices this long after the last frame stored. */
    static constexpr int kHeadDelayMs = 5000;

    /** @brief The bootstrap sends at most this many bytes of message entries a second. */
    static constexpr qint64 kBootBytesPerSecond = 1024 * 1024;

    /** @brief A log read past this (and twice the last snapshot) is folded. */
    static constexpr qint64 kFoldFloorBytes = 32LL * 1024 * 1024;

    /** @brief Most bytes of entries kept for a sibling. */
    static constexpr qint64 kCacheBytes = 16LL * 1024 * 1024;

    SyncLogController(session::ClientSession* session, MessageController* messageController,
                      network::SocketManager* socketManager, QObject* parent = nullptr);
    ~SyncLogController() override;

    void connectSignals();

    /** @brief The stores, each behind its adapter. */
    void setAdapters(network::SyncAdapters adapters);

    void setMessageHooks(MessageHooks hooks) { hooks_ = std::move(hooks); }
    void setOwnControlSender(std::function<bool(const QString&)> sender) { ownControlSender_ = std::move(sender); }
    void setSiblingSource(std::function<QList<Sibling>()> source) { siblings_ = std::move(source); }

    /** @brief The account's verified device list (empty while none), and how to ask for it again. */
    void setDeviceListSource(std::function<QStringList()> source, std::function<void()> refresh) {
        deviceIds_ = std::move(source);
        refreshDevices_ = std::move(refresh);
    }

    /** @brief Writers whose entries count (SyncGate). */
    using Gate = network::SyncGate;

    /** @return Whether it runs: an account open and this device linked. */
    bool isActive() const { return active_; }

    /** @return Whether the switch is on (as the server last said; on until it says). */
    bool historyEnabled() const { return enabled_; }

    /** @return Whether the server has said anything of the switch and the size yet. */
    bool known() const { return known_; }

    /** @return Bytes the log holds on the server (entries and pinned files). */
    qint64 usedBytes() const { return used_; }

    /** @return The server's cap for the log, bytes. */
    qint64 capBytes() const { return cap_; }

    /** @return Whether a switch is on its way to the server. */
    bool switching() const { return switching_; }

    /** @return Whether a gap is shown: entries of another device the log has not handed over. */
    bool gapsVisible() const { return gapsVisible_; }
    /** @return Whether a whole read of the log finished since start (a recovering device's restore is done then). */
    bool hasReadOnce() const { return readOnce_; }
    /** @return The rows this device could not open, by seq, with when it first met each (17d-3). */
    const QMap<qint64, qint64>& unreadableRows() const { return unreadable_; }

    /** @brief For the UI harness: shows the state as given, without a server. */
    void showStateForTests(bool enabled, qint64 used, qint64 cap, bool gaps);

public slots:
    /** @brief The account is open and this device linked: loads what was kept. */
    void start();

    /** @brief Signing out or switching servers: saves, stops every worker, forgets the account. */
    void stop();

    /** @brief A hello answered linked on this connection: reads, catches up, writes what waits. */
    void onLinked();

    /** @brief The connection dropped: what is in flight goes again on the next. */
    void onConnectionLost();

    /** @brief A store changed: compared with the ledger soon. @param within Only keys starting with it (empty: all). */
    void noteItemsChanged(const QString& within = QString());

    void onMessageKept(const QString& peerUserId, const QString& messageId, bool own, const QString& body, qint64 timestampMs);
    void onMessageEditKept(const QString& peerUserId, const QString& messageId, const QString& body);
    void onMessageRemovalKept(const QString& peerUserId, const QString& messageId);

    /** @brief Another own device's head (sync-head control). */
    void onSyncHead(const QString& deviceId, quint64 counter, const QByteArray& hash);

    /** @brief A device left the account: its chain is no longer waited for, its later rows not taken. */
    void onDeviceRemoved(const QString& deviceId);

    /** @brief The verified device list as it is now. */
    void onDeviceList(const QStringList& deviceIds);

    /** @brief The switch, after the user confirmed turning it off. */
    void setHistoryEnabled(bool enabled);

    /** @brief The local master key was replaced: what is written from now on is sealed under the new one. */
    void onMasterKeyReplaced();

    /**
     * @brief Start over on this device: the server's log goes with it, so does what was kept of it. Also
     *        before a recovery with a backup code adds this device (17d-3): it reads the log from its start.
     */
    void forgetLog();

    /**
     * @brief The account's list a recovery with a backup code was checked against, when it took a device off
     *        to make room (17d-3).
     *
     * The list this device joins no longer has that device, yet it was on a verified list: what it wrote
     * counts as any removed device's does. A seed (takeSeed()) of those devices, none removed: the one
     * not on the list joined counts as removed where the first whole read ended.
     */
    void takeRecoveryList(const QStringList& deviceIds);

    /**
     * @brief Who wrote to the log, as the keyring wrap or the link transfer says it (SyncGate::Seed, 17d-3).
     *
     * A device that joins after a removal cannot learn the removed device from the list it joins;
     * the seed names it, with where it was removed, so its earlier rows count here as on any device
     * that saw it listed. Taken now when running, else when the state is next read (this account only).
     * @param seed SyncGate::seedJson() of the device that wrote it; checked strictly (parseSeed()).
     * @return false when it is malformed (nothing taken).
     */
    bool takeSeed(const QJsonObject& seed);

    /** @return The writer gate as a seed (SyncGate::seedJson()), for the keyring wrap and a link; empty before the state is read. */
    QJsonObject gateSeed() const;

    /**
     * @brief The account keys here changed (a sibling's account-keys marker, 17d-3): rows that did not open
     *        are read again from the first of them.
     */
    void onKeysChanged();

    /**
     * @brief Another of the account's devices holds no SK of @p version either (its keys-none marker, 17d-3):
     *        rows under it may go Stale (SyncGate::goesStale()) even when it is newer than the ring here.
     */
    void onKeysAbsent(quint32 version);

signals:
    /** @brief The switch, its size line, or whether it is on its way changed. */
    void stateChanged();

    /** @brief A gap opened or closed. */
    void gapsChanged(bool visible);
    /**
     * @brief How far the first whole read since start is (17d-3: a recovering device's progress).
     * @param bytesRead Bytes of entries read so far.
     * @param bytesTotal What the log holds on the server, entries and pinned files (0 when not known).
     */
    void readProgress(qint64 bytesRead, qint64 bytesTotal);
    /** @brief The first whole read since start finished: everything the log held is applied. */
    void firstReadDone();

private:
    // --- What is kept between runs (SyncLogController.cpp) ---
    struct Boot {
        bool items = false;        ///< The first scan after the first read is done.
        bool messages = false;     ///< Every kept conversation's history went to the log.
        QStringList peersDone;     ///< Conversations done so far (messages and DM pins).
    };

    /** @brief One entry read (from the log or a sibling), opened and checked, waiting to be applied. */
    struct Opened {
        qint64 seq = 0;                ///< 0 from a sibling.
        quint32 skv = 0;
        QString device;                ///< The row's writer (the server's binding); the entry's d from a sibling.
        network::SyncCrypto::Kind kind = network::SyncCrypto::Kind::Item;
        std::optional<network::SyncEntry> entry;   ///< Kinds 1, 2, 4.
        std::optional<network::SyncSnapshot::Page> page;   ///< Kind 3.
        QByteArray plaintext;          ///< As read: the entry (pages are parsed instead).
        QByteArray link;
        qint64 blobBytes = 0;
        bool rejected = false;         ///< Did not open or check: skipped (its counter stays missing).
        bool unopened = false;         ///< No SK held here opens it (17d-3: counted toward the week's rule).
        bool missingSk = false;        ///< No SK of its version is held here at all (17d-3: asked of a sibling).
        quint32 rowSkv = 0;            ///< The version the row names, opened or not.
        bool ahead = false;            ///< Stamped more than a day ahead: its link counts, its content does not.
    };

    /** @brief What waits to be applied, in order; seq is how far the applied cursor moves once it is. */
    struct Applying {
        enum class Type { Entry, Record, PageDone, Cursor } type = Type::Entry;
        qint64 seq = 0;
        Opened opened;                         ///< Entry; PageDone (its page without records).
        QString key;                           ///< Record.
        network::Hlc t;                        ///< Record.
        QJsonValue value;                      ///< Record.
    };

    /** @brief The snapshot whose pages are being read: page 0's heads wait until every page was applied. */
    struct SnapGroup {
        QString compactionId;
        qint64 firstSeq = 0;
        QSet<int> seen;
        int count = 0;
        bool haveHead = false;
        QMap<QString, network::SyncEntry::Head> heads;
        QMap<QString, QList<network::SyncChain::Run>> runs;
        qint64 bytes = 0;
    };

    /** @brief Opens and checks one row of the log; on a worker, nothing but its arguments. */
    static Opened openRow(const syncwire::ReadEntry& row, const QList<QByteArray>& sks, const QByteArray& serverKey,
                          const QString& userId);

    /** @return The SKs of every version @p rows name, copied apart from the key file's (wipe them with wipeSks()). */
    QHash<quint32, QList<QByteArray>> sksFor(const QList<syncwire::ReadEntry>& rows);
    static void wipeSks(const QHash<quint32, QList<QByteArray>>& sks);

    /** @brief Zeroes the bytes every copy of @p bytes shares (no detach). */
    static void wipeShared(const QByteArray& bytes);

    /** @brief Checks one entry a sibling handed over. */
    static Opened openPeerEntry(const network::SyncPeer::Entry& entry);

    QString statePath() const;
    QString cachePath() const;
    struct Loaded;
    static std::shared_ptr<Loaded> readKept(const QString& statePath, const QString& cachePath, const QByteArray& key,
                                            const QString& deviceId);
    void loaded(const std::shared_ptr<Loaded>& state);
    void whenLoaded(std::function<void()> call);
    void goOnline();
    QJsonObject stateJson() const;
    void scheduleSave();
    void saveNow(bool wait);
    void scheduleCacheSave();
    void saveCache(bool wait);

    network::SyncAdapter::Context context() const;
    QString ownUserId() const;
    QByteArray serverKey() const;
    network::AccountKeys::Keys keys() const;
    bool online() const;
    void setKnown(qint64 used, qint64 cap, std::optional<bool> enabled);
    void noteEnabled(bool enabled, bool byThisDevice);
    void noteSysHistory(const network::Hlc& t, const QJsonValue& value);
    void updateGaps();
    void noteRemoved(const QString& deviceId);

    // --- Writing ---
    void enqueueItem(const QString& key, const QJsonValue& value);
    void enqueueMessage(const network::SyncEntry::Draft& draft, const QStringList& pins);
    void scanItems(const QString& within);
    void pump();
    void onAppendAnswer(const QJsonObject& obj);
    static QStringList pinsOf(const QString& body);

    // --- Reading and applying ---
    void read();
    void onReadAnswer(const QJsonObject& obj);
    void openEntries(const QList<syncwire::ReadEntry>& rows, std::function<void(QList<Opened>)> done);
    void queueOpened(QList<Opened> opened, qint64 upto);
    void queueSibling(const QList<Opened>& opened);
    void drain();
    void applyEntry(const Opened& o);
    void applyValue(const QString& key, const network::Hlc& t, const QJsonValue& value);
    void flushMessages();
    void takePage(const Opened& page);
    void checkPageDone();
    int batchedMessages() const;
    void readSettled();
    /** @brief Notes rows that did not open (and asks a sibling for SKs missing here), drops those that now open. */
    /** @brief Takes one seed into the gate; its writers with no removal known are cut after the first read. */
    void applySeed(const network::SyncGate::Seed& seed);

    /** @brief The end of the first read from seq 0: held rows of writers known by now queued, the rest dropped. @return Whether any were queued. */
    bool releaseHeld();

    void noteUnreadable(const QList<Opened>& opened);
    /** @brief Reads again from the first row that did not open, when nothing is in flight. */
    void rewindToUnreadable();

    // --- Bootstrap ---
    void continueBootstrap();
    void bootTick();

    // --- Compaction (SyncLogCompaction.cpp) ---
    enum class FoldPhase { Idle, Beginning, Reading, Folding, Committing };
    struct FoldWork;
    void maybeFold();
    void startFold(bool dropAll, qint64 budgetBytes);
    void onFoldBegin(const QJsonObject& obj);
    void foldRead();
    void onFoldRead(const QJsonObject& obj);
    void finishFoldRead();
    void foldStep();
    void onFoldAppend(const QJsonObject& obj);
    void onFoldCommit(const QJsonObject& obj);
    void abortFold(const QString& why, int retryAfterSeconds = 0);

    // --- Catch-up (SyncLogCatchUp.cpp) ---
    struct PeerRun {
        QString pairId;
        QString peerDeviceId;
        bool asker = false;
        std::unique_ptr<network::SyncPeer> peer;
        int inFlight = 0;
        bool helloDone = false;
        bool endWhenSent = false;     ///< Both streams are whole: END once the last payload is out.
        QElapsedTimer quiet;
    };
    void maybeCatchUp();
    void offerNext();
    void finishCatchUp();
    void onPeerFrame(quint32 magic, const QJsonObject& obj);
    void startPeer(const syncwire::Paired& paired);
    void peerPayload(PeerRun& run, const QByteArray& payload);
    void pushLacking(PeerRun& run);
    void pumpPeer(PeerRun& run);
    void endPeer(const QString& pairId, const QString& reason, bool tell);
    void endAllPeers(const QString& reason);
    void cacheEntry(const QString& device, quint64 counter, network::SyncCrypto::Kind kind, const QByteArray& plaintext);

    // --- Frames ---
    void onSyncFrame(quint32 magic, const QJsonObject& obj);
    void onRefusal(const QString& code, const QJsonObject& obj);

    /** @brief Runs @p work on a worker; @p done on this thread, unless stopped meanwhile. */
    template <class R>
    void runWorker(std::function<R()> work, std::function<void(R)> done);
    void waitForWorkers();

    session::ClientSession* session_;
    MessageController* messageController_;
    network::SocketManager* socketManager_;

    network::SyncAdapters adapters_;
    MessageHooks hooks_;
    std::function<bool(const QString&)> ownControlSender_;
    std::function<QList<Sibling>()> siblings_;
    std::function<QStringList()> deviceIds_;
    std::function<void()> refreshDevices_;

    // The account this runs for.
    bool active_ = false;
    QString accountId_;
    QString deviceId_;
    QByteArray masterKey_;                ///< Held while it runs, as the other sealed stores hold it.
    QList<QByteArray> staleKeys_;         ///< Replaced master keys a worker may still hold: wiped once none runs.
    bool loaded_ = false;                 ///< The kept state was read (on a worker) and taken.
    QList<std::function<void()>> preload_;   ///< Calls that came before it was.
    quint64 generation_ = 0;
    std::shared_ptr<std::atomic_bool> cancel_;
    QList<QObject*> workers_;

    // Kept state.
    network::SyncCursor cursor_;          ///< How far the log was asked for, and applied.
    Gate gate_;
    network::Hlc sysOff_;                 ///< The newest switch-off record taken.
    network::SyncChain chain_;
    network::SyncWriter writer_;
    network::SyncLedger ledger_;
    network::HlcClock clock_;
    bool enabled_ = true;
    bool known_ = false;
    qint64 used_ = 0;
    qint64 cap_ = 0;
    qint64 snapBytes_ = 0;
    qint64 logBytes_ = 0;
    qint64 lastOnlineMs_ = 0;
    Boot boot_;

    // The connection.
    enum class Slot { None, Reader, Writer, Fold };
    bool linked_ = false;
    Slot readSlot_ = Slot::None;          ///< Whose READ is out: one at a time, answers come in order.
    Slot appendSlot_ = Slot::None;        ///< Whose APPEND is out.
    bool readBusy_ = false;               ///< The reader's page is out, opening or being applied.
    bool readAgain_ = false;              ///< Asked while one was out.
    bool readOnce_ = false;               ///< A whole read finished since start.
    bool readMore_ = false;               ///< The last page said more.
    bool switching_ = false;
    bool switchWanted_ = true;
    bool sysPending_ = false;             ///< This device's switch-off record is not stored yet: the fold waits.
    qint64 holdUntilMs_ = 0;              ///< Refused entries go again after this.
    bool gapsVisible_ = false;
    qint64 readBytes_ = 0;                ///< Bytes read in the first whole read since start (readProgress()).
    QMap<qint64, qint64> unreadable_;     ///< Rows no SK here opens: seq → when first met (ms); kept in sync_state.
    QSet<quint32> keysAsked_;             ///< SK versions asked of a sibling on this connection.
    QSet<quint32> absentSkv_;             ///< SK versions a sibling holds none of either; kept in sync_state.
    QString seedAccount_;                 ///< takeSeed() before the state was read: the account, and the seeds.
    QList<network::SyncGate::Seed> seeds_;
    QStringList seedOpen_;                ///< Seeded writers with no removal known: removed once the first read is done.
    network::SyncUnknownHold hold_;       ///< The first read from seq 0: rows of unknown writers held to its end.
    QMap<qint64, Opened> held_;           ///< Those rows, by seq.
    bool replayingHeld_ = false;          ///< The rows taken at its end are being applied; the read settles after.
    bool rewindWanted_ = false;           ///< Read again from the first unreadable row once the read in flight settles.
    QStringList scanWithin_;              ///< Asked for since the last scan; empty string = all.

    // Applying.
    std::deque<Applying> applying_;
    bool draining_ = false;
    bool opening_ = false;                ///< A page is opening on a worker.
    QHash<QString, QList<Message>> messageBatch_;
    SnapGroup snap_;
    QString snapQueued_;                  ///< The compaction id of the newest page queued.
    qint64 snapQueuedSeq_ = 0;            ///< Its first page's seq: the saved cursor stays below it until applied.
    QList<Opened> stashed_;               ///< A page with writers not on any list yet: waits for the list.
    qint64 stashedUpto_ = 0;
    bool listAsked_ = false;

    // Bootstrap.
    bool bootLoading_ = false;
    QString bootPeer_;
    QList<Message> bootQueue_;

    // Compaction.
    FoldPhase fold_ = FoldPhase::Idle;
    std::shared_ptr<FoldWork> foldWork_;
    bool foldWanted_ = false;
    bool foldBusy_ = false;               ///< A READ of the fold's is out or its page is folding in.
    bool foldDropAll_ = false;
    qint64 foldBudget_ = 0;
    qint64 foldRetryAtMs_ = 0;

    // Catch-up.
    QHash<QString, std::shared_ptr<PeerRun>> peers_;
    QList<QString> candidates_;
    QString offeredTo_;
    bool catchingUp_ = false;
    bool caughtUpThisConnection_ = false;

    // Cache for siblings: per device, per counter.
    struct Cached {
        network::SyncCrypto::Kind kind = network::SyncCrypto::Kind::Item;
        QByteArray plaintext;
    };
    QHash<QString, QMap<quint64, Cached>> cache_;
    QList<QPair<QString, quint64>> cacheOrder_;
    qint64 cacheBytes_ = 0;

    // Timers.
    QTimer* readTimer_ = nullptr;
    QTimer* scanTimer_ = nullptr;
    QTimer* scanSoon_ = nullptr;
    QTimer* headTimer_ = nullptr;
    QTimer* saveTimer_ = nullptr;
    QTimer* cacheTimer_ = nullptr;
    QTimer* bootTimer_ = nullptr;
    QTimer* retryTimer_ = nullptr;
    QTimer* onlineTimer_ = nullptr;
    QTimer* peerTimer_ = nullptr;
    QTimer* pushedTimer_ = nullptr;
    QTimer* listTimer_ = nullptr;
    QTimer* offerTimer_ = nullptr;

    bool saving_ = false;
    bool saveAgain_ = false;
    bool cacheSaving_ = false;
    bool cacheDirty_ = false;
    bool testState_ = false;
};

template <class R>
void SyncLogController::runWorker(std::function<R()> work, std::function<void(R)> done) {
    auto* watcher = new QFutureWatcher<R>(this);
    workers_.append(watcher);
    const quint64 generation = generation_;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, done = std::move(done)] {
        workers_.removeAll(watcher);
        watcher->deleteLater();
        if (workers_.isEmpty()) {
            for (const QByteArray& key : staleKeys_) wipeShared(key);
            staleKeys_.clear();
        }
        // Stopped meanwhile, or started again for another account: what it made is not this run's.
        if (generation != generation_ || !active_) return;
        done(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

} // namespace synapsys::controller
