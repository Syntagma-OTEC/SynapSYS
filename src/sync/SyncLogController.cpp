#include "SyncLogController.h"

#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>
#include <sodium.h>

#include <algorithm>

#include "src/controllers/chat/MessageController.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/network/wire/DmControl.h"
#include "src/content/MessageMarkup.h"

using synapsys::network::AccountFiles;
using synapsys::network::SealedFiles;
using synapsys::network::AccountKeys;
using synapsys::network::Hlc;
using synapsys::network::SyncChain;
using synapsys::network::SyncCrypto;
using synapsys::network::SyncEntry;
using synapsys::network::SyncLedger;
using synapsys::network::SyncWriter;
namespace SyncKeys = synapsys::network::SyncKeys;
namespace SyncLink = synapsys::network::SyncLink;

namespace synapsys::controller {

namespace {
    using Kind = SyncCrypto::Kind;

    constexpr int kStateVersion = 1;

    /** @brief A slice of applying stops after this long, so the window keeps drawing. */
    constexpr qint64 kSliceMs = 8;

    /** @brief A slice also stops once this many messages wait for their conversations. */
    constexpr int kFlushAt = 256;

    /** @brief A page whose writers are on no list waits this long for the list. */
    constexpr int kListWaitMs = 30000;

    /** @brief An offer of a catch-up not paired within this goes to the next sibling. */
    constexpr int kOfferWaitMs = 30000;

    /** @brief Refused entries go again after this. */
    constexpr qint64 kHoldMs = 30000;

    /** @brief Most rows that did not open kept with when they were first met. */
    constexpr int kMaxUnreadable = 4096;
    constexpr int kMaxAbsent = 256;

    qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

    QString b64(const QByteArray& bytes) { return QString::fromLatin1(bytes.toBase64()); }

    QString sysHistoryKey() { return SyncKeys::sys(QStringLiteral("history")); }

    /** @return The heads a switch-off record carries: {deviceId: {c, h}}. */
    QMap<QString, SyncEntry::Head> headsOf(const QJsonValue& value) {
        QMap<QString, SyncEntry::Head> out;
        const QJsonObject heads = value.toObject().value("h").toObject();
        for (auto it = heads.begin(); it != heads.end() && out.size() < SyncChain::kMaxDevices; ++it) {
            const QJsonObject h = it.value().toObject();
            const double c = h.value("c").toDouble(-1);
            const QByteArray hash = QByteArray::fromBase64(h.value("h").toString().toLatin1());
            if (!model::ids::isDeviceId(it.key()) || c < 1 || c > static_cast<double>(SyncEntry::kMaxCounter)
                || hash.size() != SyncEntry::kHashBytes)
                continue;
            out.insert(it.key(), { static_cast<quint64>(c), hash });
        }
        return out;
    }

    QJsonObject headsJson(const QMap<QString, SyncEntry::Head>& heads) {
        QJsonObject out;
        for (auto it = heads.constBegin(); it != heads.constEnd(); ++it)
            out.insert(it.key(), QJsonObject{ { "c", static_cast<double>(it->c) }, { "h", b64(it->hash) } });
        return out;
    }
}

// --- Keys ---

QHash<quint32, QList<QByteArray>> SyncLogController::sksFor(const QList<syncwire::ReadEntry>& rows) {
    AccountKeys::Keys k = keys();

    // A newer SK than any before: older ones count only for a while after it (the gate).
    if (k.isValid() && k.version > gate_.skv) {
        gate_.noteKeys(k.version, cursor_.read());
        scheduleSave();
    }

    // Copies of their own, so the key file's are wiped here and the worker's when it is done.
    QHash<quint32, QList<QByteArray>> out;
    for (const syncwire::ReadEntry& row : rows) {
        if (out.contains(row.skv)) continue;
        QList<QByteArray> copies;
        for (const QByteArray& sk : k.sksFor(row.skv)) copies.append(QByteArray(sk.constData(), sk.size()));
        out.insert(row.skv, copies);
    }
    k.wipe();
    return out;
}

void SyncLogController::wipeSks(const QHash<quint32, QList<QByteArray>>& sks) {
    for (const QList<QByteArray>& list : sks)
        for (const QByteArray& sk : list) synapsys::crypto::zeroShared(sk);
}

SyncLogController::Opened SyncLogController::openRow(const syncwire::ReadEntry& row, const QList<QByteArray>& sks,
                                                     const QByteArray& serverKey, quint64 userId) {
    Opened o;
    o.seq = row.seq;
    o.kind = row.kind;
    o.blobBytes = row.blob.size();
    o.rejected = true;
    o.unopened = true;
    o.missingSk = sks.isEmpty();
    o.rowSkv = row.skv;

    // Every SK of that version this device holds (two after a settled fork).
    std::optional<QByteArray> plain;
    QByteArray usedSk;
    const SyncCrypto::Envelope env{ serverKey, userId, row.skv, row.tag, row.kind };
    for (const QByteArray& sk : sks) {
        plain = SyncCrypto::open(sk, env, row.blob);
        if (plain) {
            usedSk = sk;
            break;
        }
    }
    if (!plain) return o;

    o.unopened = false;
    o.skv = row.skv;
    o.device = row.device;

    // A page: read here, its tag the writer's over its compaction id and index.
    if (row.kind == Kind::SnapshotPage) {
        auto page = network::SyncSnapshot::readPage(*plain);
        synapsys::crypto::zeroShared(*plain);
        if (!page) return o;
        if (SyncCrypto::tag(SyncCrypto::tagKey(usedSk), SyncLink::pageTagKey(page->compactionId, page->index)) != row.tag)
            return o;
        o.page = std::move(page);
        o.rejected = false;
        return o;
    }

    const auto entry = SyncEntry::parse(*plain);
    if (!entry || !entry->isValid() || entry->device != row.device) return o;

    // The kind says what the key may be, and the tag must be the writer's over it.
    const bool messageKey = SyncKeys::isMessageKey(entry->key);
    QString tagged = entry->key;
    if (row.kind == Kind::Tombstone) {
        if (!SyncLink::isStub(*entry)) return o;
        tagged = SyncLink::stubTagKey(entry->device, entry->counter);
    } else if ((row.kind == Kind::Message) != messageKey) {
        return o;
    }
    if (SyncCrypto::tag(SyncCrypto::tagKey(usedSk), tagged) != row.tag) return o;

    o.entry = *entry;
    o.plaintext = *plain;
    o.link = SyncLink::linkHash(*entry, row.kind);
    o.rejected = false;
    return o;
}

SyncLogController::Opened SyncLogController::openPeerEntry(const network::SyncPeer::Entry& in) {
    Opened o;
    o.kind = in.kind;
    o.rejected = true;
    if (in.kind == Kind::SnapshotPage) return o;

    const auto entry = SyncEntry::parse(in.plaintext);
    if (!entry || !entry->isValid()) return o;
    o.device = entry->device;
    if (in.kind == Kind::Tombstone ? !SyncLink::isStub(*entry) : (in.kind == Kind::Message) != SyncKeys::isMessageKey(entry->key))
        return o;

    o.entry = *entry;
    o.plaintext = in.plaintext;
    o.link = SyncLink::linkHash(*entry, in.kind);
    o.rejected = false;
    return o;
}

SyncLogController::SyncLogController(session::ClientSession* session, MessageController* messageController,
                                     network::SocketManager* socketManager, QObject* parent)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      socketManager_(socketManager),
      cancel_(std::make_shared<std::atomic_bool>(false))
{
    const auto timer = [this](int ms, bool single, auto slot) {
        auto* t = new QTimer(this);
        t->setInterval(ms);
        t->setSingleShot(single);
        connect(t, &QTimer::timeout, this, slot);
        return t;
    };
    readTimer_ = timer(kReadEveryMs, false, [this] { read(); });
    scanTimer_ = timer(kScanEveryMs, false, [this] { scanItems(QString()); });
    scanSoon_ = timer(1500, true, [this] {
        const QStringList within = scanWithin_;
        scanWithin_.clear();
        if (within.contains(QString())) scanItems(QString());
        for (const QString& w : within)
            if (!w.isEmpty()) scanItems(w);
    });
    headTimer_ = timer(kHeadDelayMs, true, [this] {
        const SyncEntry::Head head = chain_.head(deviceId_);
        if (active_ && head.c > 0 && ownControlSender_) ownControlSender_(utils::DmControl::encodeSyncHead(head.c, head.hash));
    });
    saveTimer_ = timer(5000, true, [this] { saveNow(false); });
    cacheTimer_ = timer(30000, true, [this] { saveCache(false); });
    bootTimer_ = timer(250, false, [this] { bootTick(); });
    retryTimer_ = timer(30000, true, [this] {
        pump();
        if (readAgain_) read();
        if (foldWanted_) maybeFold();
    });
    onlineTimer_ = timer(60000, false, [this] {
        if (!online()) return;
        lastOnlineMs_ = nowMs();
        scheduleSave();
    });
    peerTimer_ = timer(5000, false, [this] {
        // A catch-up that went quiet for a minute ends.
        QStringList quiet;
        for (auto it = peers_.cbegin(); it != peers_.cend(); ++it)
            if ((*it)->quiet.isValid() && (*it)->quiet.elapsed() > 60000) quiet << it.key();
        for (const QString& id : quiet) endPeer(id, QStringLiteral("TIMEOUT"), true);
    });
    pushedTimer_ = timer(400, true, [this] { read(); });

    // The list did not come: the page goes again later, nothing of it taken.
    listTimer_ = timer(kListWaitMs, true, [this] {
        if (stashed_.isEmpty()) return;
        qWarning() << "Sync: a page names devices on no list, and no list came; read again later";
        stashed_.clear();
        listAsked_ = false;
        readBusy_ = false;
        readAgain_ = true;
        retryTimer_->start(60000);
    });
    offerTimer_ = timer(kOfferWaitMs, true, [this] {
        if (catchingUp_) offerNext();
    });
}

SyncLogController::~SyncLogController() {
    // The session and the connection may be gone already: nothing is sent from here, only written.
    linked_ = false;
    stop();
    waitForWorkers();
}

void SyncLogController::connectSignals() {
    connect(messageController_, &MessageController::syncFrame, this, &SyncLogController::onSyncFrame);
    connect(messageController_, &MessageController::deviceRefusal, this, &SyncLogController::onRefusal);
}

void SyncLogController::setAdapters(network::SyncAdapters adapters) {
    adapters_ = std::move(adapters);
}

void SyncLogController::showStateForTests(bool enabled, qint64 used, qint64 cap, bool gaps) {
    // Stopped first: nothing the server says afterwards moves what is shown.
    if (!testState_) stop();
    testState_ = true;
    enabled_ = enabled;
    known_ = true;
    used_ = used;
    cap_ = cap;
    switching_ = false;
    gapsVisible_ = gaps;
    emit stateChanged();
    emit gapsChanged(gaps);
}

// --- Lifecycle ---

void SyncLogController::start() {
    if (active_ || testState_) return;
    const QString account = session_->dmAccountId();
    const QString device = session_->dmDeviceId();
    if (account.isEmpty() || !model::ids::isDeviceId(device) || session_->dmMasterKey().isEmpty()) return;

    accountId_ = account;
    deviceId_ = device;
    masterKey_ = QByteArray(session_->dmMasterKey().constData(), session_->dmMasterKey().size());
    cancel_ = std::make_shared<std::atomic_bool>(false);
    ++generation_;
    active_ = true;
    loaded_ = false;
    writer_ = SyncWriter(deviceId_);
    clock_ = network::HlcClock(deviceId_);
    for (const auto& adapter : adapters_) adapter->invalidate();

    // What was kept is read on a worker; whatever comes meanwhile waits for it.
    const QString statePath = this->statePath();
    const QString cachePath = this->cachePath();
    const QByteArray key = masterKey_;
    const QString dev = deviceId_;
    runWorker<std::shared_ptr<Loaded>>([statePath, cachePath, key, dev] { return readKept(statePath, cachePath, key, dev); },
                                       [this](std::shared_ptr<Loaded> state) { loaded(state); });

    scanTimer_->start();
    onlineTimer_->start();
    peerTimer_->start();
    emit stateChanged();
}

void SyncLogController::stop() {
    if (!active_) return;

    endAllPeers(QStringLiteral("ENDED"));
    waitForWorkers();
    saveNow(true);
    saveCache(true);

    active_ = false;
    ++generation_;
    for (QTimer* t : { readTimer_, scanTimer_, scanSoon_, headTimer_, saveTimer_, cacheTimer_, bootTimer_, retryTimer_,
                       onlineTimer_, peerTimer_, pushedTimer_, listTimer_, offerTimer_ })
        t->stop();

    // Nothing of the account stays in memory: the key's bytes go wherever a copy shares them.
    synapsys::crypto::zeroShared(masterKey_);
    masterKey_.clear();
    for (const QByteArray& stale : staleKeys_) synapsys::crypto::zeroShared(stale);
    staleKeys_.clear();
    for (const auto& adapter : adapters_) adapter->invalidate();
    accountId_.clear();
    deviceId_.clear();
    loaded_ = false;
    preload_.clear();
    cursor_ = network::SyncCursor();
    gate_ = Gate();
    sysOff_ = Hlc();
    sysPending_ = false;
    holdUntilMs_ = 0;
    readBytes_ = 0;
    unreadable_.clear();
    keysAsked_.clear();
    absentSkv_.clear();
    rewindWanted_ = false;
    snap_ = SnapGroup();
    snapQueued_.clear();
    snapQueuedSeq_ = 0;
    stashed_.clear();
    stashedUpto_ = 0;
    listAsked_ = false;
    seedOpen_.clear();
    held_.clear();
    hold_ = network::SyncUnknownHold();
    replayingHeld_ = false;
    chain_ = SyncChain();
    writer_ = SyncWriter();
    ledger_ = SyncLedger();
    clock_ = network::HlcClock();
    enabled_ = true;
    known_ = false;
    used_ = cap_ = snapBytes_ = logBytes_ = lastOnlineMs_ = 0;
    boot_ = Boot();
    linked_ = false;
    readSlot_ = appendSlot_ = Slot::None;
    readBusy_ = readAgain_ = readOnce_ = readMore_ = switching_ = false;
    scanWithin_.clear();
    applying_.clear();
    draining_ = opening_ = false;
    messageBatch_.clear();
    bootLoading_ = false;
    bootPeer_.clear();
    bootQueue_.clear();
    fold_ = FoldPhase::Idle;
    foldWork_.reset();
    foldWanted_ = foldDropAll_ = foldBusy_ = false;
    foldBudget_ = foldRetryAtMs_ = 0;
    candidates_.clear();
    offeredTo_.clear();
    catchingUp_ = caughtUpThisConnection_ = false;
    cache_.clear();
    cacheOrder_.clear();
    cacheBytes_ = 0;
    cacheDirty_ = false;

    const bool hadGaps = gapsVisible_;
    gapsVisible_ = false;
    if (hadGaps) emit gapsChanged(false);
    emit stateChanged();
}

void SyncLogController::waitForWorkers() {
    if (cancel_) cancel_->store(true);
    const QList<QObject*> running = workers_;
    for (QObject* w : running)
        if (auto* watcher = dynamic_cast<QFutureWatcherBase*>(w)) watcher->waitForFinished();
}

void SyncLogController::onLinked() {
    start();
    if (!active_) return;
    linked_ = true;
    if (!loaded_) return;   // goOnline() once the kept state is read
    goOnline();
}

void SyncLogController::goOnline() {
    if (!active_ || !loaded_ || !linked_) return;

    // A new connection: nothing of the last one is out any more.
    if (appendSlot_ == Slot::Writer) writer_.requeueInFlight();
    appendSlot_ = Slot::None;
    readSlot_ = Slot::None;
    if (!opening_ && applying_.empty()) readBusy_ = false;
    if (fold_ != FoldPhase::Idle) abortFold(QStringLiteral("reconnected"));
    endAllPeers(QStringLiteral("GONE"));
    if (switching_) {
        switching_ = false;
        emit stateChanged();
    }

    // Away long enough: a sibling too, while the log is read.
    const qint64 now = nowMs();
    const bool away = lastOnlineMs_ > 0 && now - lastOnlineMs_ > kCatchUpAfterMs;
    lastOnlineMs_ = now;
    scheduleSave();
    readTimer_->start();

    if (away && !caughtUpThisConnection_ && siblings_) maybeCatchUp();
    read();
    pump();
}

void SyncLogController::onConnectionLost() {
    if (!active_) return;
    linked_ = false;
    if (appendSlot_ == Slot::Writer) writer_.requeueInFlight();
    appendSlot_ = Slot::None;
    readSlot_ = Slot::None;
    if (!opening_ && applying_.empty()) readBusy_ = false;
    if (fold_ != FoldPhase::Idle) abortFold(QStringLiteral("connection lost"));
    peers_.clear();
    candidates_.clear();
    offeredTo_.clear();
    catchingUp_ = false;
    caughtUpThisConnection_ = false;
    readTimer_->stop();
    offerTimer_->stop();
    listTimer_->stop();
    keysAsked_.clear();
    stashed_.clear();
    listAsked_ = false;
    if (switching_) {
        switching_ = false;
        emit stateChanged();
    }
}

void SyncLogController::onMasterKeyReplaced() {
    if (!active_ || session_->dmAccountId() != accountId_ || session_->dmMasterKey().isEmpty()) return;

    // A worker may still seal under the old key: its bytes go once none runs.
    if (workers_.isEmpty()) synapsys::crypto::zeroShared(masterKey_);
    else staleKeys_.append(masterKey_);
    masterKey_ = QByteArray(session_->dmMasterKey().constData(), session_->dmMasterKey().size());
    scheduleSave();
    scheduleCacheSave();
}

void SyncLogController::takeRecoveryList(const QStringList& deviceIds) {
    QStringList listed;
    for (const QString& id : deviceIds)
        if (model::ids::isDeviceId(id) && !listed.contains(id) && listed.size() < Gate::kMaxSeed) listed << id;
    if (listed.isEmpty()) return;
    takeSeed(QJsonObject{ { "listed", QJsonArray::fromStringList(listed) }, { "removed", QJsonObject() } });
}

bool SyncLogController::takeSeed(const QJsonObject& seed) {
    const std::optional<Gate::Seed> parsed = Gate::parseSeed(seed);
    if (!parsed) {
        qWarning() << "Sync: a writer seed did not read; not taken";
        return false;
    }

    // Running for this account: now. Else kept for the next start of it.
    const QString account = session_->dmAccountId();
    if (active_ && loaded_ && account == accountId_) {
        applySeed(*parsed);
        return true;
    }
    if (seedAccount_ != account) seeds_.clear();
    seedAccount_ = account;
    if (seeds_.size() < 8) seeds_ << *parsed;
    return true;
}

QJsonObject SyncLogController::gateSeed() const {
    return active_ && loaded_ ? gate_.seedJson() : QJsonObject();
}

void SyncLogController::applySeed(const Gate::Seed& seed) {
    const QStringList open = gate_.takeSeed(seed);

    // No removal known for these: what they wrote counts up to where the first read ends, as for a
    // device removed then (later: where this device stands now).
    for (const QString& id : open) {
        if (gate_.current.contains(id)) continue;
        if (readOnce_) noteRemoved(id);
        else if (!seedOpen_.contains(id)) seedOpen_ << id;
    }
    scheduleSave();
}

void SyncLogController::forgetLog() {
    // Not running (stopped, or never started this login): what it kept for the account goes all the same.
    const QString account = active_ ? accountId_ : session_->dmAccountId();
    if (account.isEmpty()) return;
    const QString path = AccountFiles::accountFile(QStringLiteral("sync_state_"), account);
    const QString cache = AccountFiles::accountFile(QStringLiteral("sync_cache_"), account);
    stop();
    SealedFiles::removeFile(path);
    SealedFiles::removeFile(cache);
}

// --- Kept state ---

QString SyncLogController::statePath() const {
    return AccountFiles::accountFile(QStringLiteral("sync_state_"), accountId_);
}

QString SyncLogController::cachePath() const {
    return AccountFiles::accountFile(QStringLiteral("sync_cache_"), accountId_);
}

struct SyncLogController::Loaded {
    QJsonObject obj;                     ///< The small fields; empty when nothing usable was kept.
    std::optional<SyncChain> chain;
    std::optional<SyncWriter> writer;
    std::optional<SyncLedger> ledger;

    struct Row {
        QString device;
        quint64 counter = 0;
        Kind kind = Kind::Item;
        QByteArray plaintext;
    };
    QList<Row> cache;
};

std::shared_ptr<SyncLogController::Loaded> SyncLogController::readKept(const QString& statePath, const QString& cachePath,
                                                                       const QByteArray& key, const QString& deviceId) {
    auto out = std::make_shared<Loaded>();
    const auto open = [&key](const QString& path) {
        QJsonObject obj;
        if (path.isEmpty() || !QFile::exists(path)) return obj;
        QByteArray plain = SealedFiles::open(key, SealedFiles::readJson(path));
        obj = QJsonDocument::fromJson(plain).object();
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        return obj;
    };

    // The state: another device's file (an id made again) or another version reads from the start.
    try {
        const QJsonObject obj = open(statePath);
        if (obj.value("v").toInt() == kStateVersion && obj.value("dev").toString() == deviceId) {
            out->chain = SyncChain::fromJson(obj.value("chain").toObject());
            out->writer = SyncWriter::fromJson(deviceId, obj.value("writer").toObject());
            out->ledger = SyncLedger::fromJson(obj.value("ledger").toObject());
            if (out->chain && out->writer && out->ledger) out->obj = obj;
            else qWarning() << "Sync: the state does not read, starting from the log";
        }
    } catch (const std::exception& e) {
        qWarning() << "Sync: the state could not be opened, starting from the log:" << e.what();
    }

    // The entries kept for siblings, oldest first.
    try {
        const QJsonObject obj = open(cachePath);
        if (obj.value("dev").toString() == deviceId) {
            for (const QJsonValue& v : obj.value("e").toArray()) {
                const QJsonArray a = v.toArray();
                const int kind = a.at(2).toInt();
                if (a.size() != 4 || !model::ids::isDeviceId(a.at(0).toString()) || !SyncCrypto::isKind(kind)) continue;
                out->cache.append({ a.at(0).toString(), static_cast<quint64>(a.at(1).toDouble()), static_cast<Kind>(kind),
                                    QByteArray::fromBase64(a.at(3).toString().toLatin1()) });
            }
        }
    } catch (const std::exception& e) {
        qWarning() << "Sync: the entries kept for siblings could not be opened:" << e.what();
    }
    return out;
}

void SyncLogController::loaded(const std::shared_ptr<Loaded>& state) {
    const QJsonObject& obj = state->obj;
    if (!obj.isEmpty()) {
        chain_ = *state->chain;
        writer_ = *state->writer;
        ledger_ = *state->ledger;
        if (const auto clock = Hlc::fromJson(obj.value("clock"))) clock_ = network::HlcClock(deviceId_, *clock);
        cursor_.restore(static_cast<qint64>(obj.value("cursor").toDouble()));
        enabled_ = obj.value("enabled").toBool(true);
        known_ = obj.value("known").toBool(false);
        used_ = static_cast<qint64>(obj.value("used").toDouble());
        cap_ = static_cast<qint64>(obj.value("cap").toDouble());
        snapBytes_ = static_cast<qint64>(obj.value("snapBytes").toDouble());
        logBytes_ = static_cast<qint64>(obj.value("logBytes").toDouble());
        lastOnlineMs_ = static_cast<qint64>(obj.value("lastOnline").toDouble());
        gate_ = Gate::fromJson(obj.value("gate").toObject());
        if (const auto off = Hlc::fromJson(obj.value("sysOff"))) sysOff_ = *off;

        const QJsonObject boot = obj.value("boot").toObject();
        boot_.items = boot.value("items").toBool();
        boot_.messages = boot.value("messages").toBool();
        for (const QJsonValue& v : boot.value("peers").toArray()) boot_.peersDone << v.toString();

        // Rows that did not open, and since when (the week's rule counts from the first meeting).
        for (const QJsonValue& v : obj.value("unread").toArray()) {
            const QJsonArray a = v.toArray();
            const qint64 seq = static_cast<qint64>(a.at(0).toDouble());
            const qint64 since = static_cast<qint64>(a.at(1).toDouble());
            if (a.size() == 2 && seq > 0 && since > 0 && unreadable_.size() < kMaxUnreadable) unreadable_.insert(seq, since);
        }
        for (const QJsonValue& v : obj.value("absent").toArray()) {
            const double version = v.toDouble();
            if (version >= 1 && version <= 4294967295.0 && absentSkv_.size() < kMaxAbsent)
                absentSkv_.insert(static_cast<quint32>(version));
        }
    }
    gate_.listed.insert(deviceId_);
    gate_.current.insert(deviceId_);

    // A first read from the log's start holds rows of writers on no list until it ends.
    seedOpen_.clear();
    held_.clear();
    hold_ = network::SyncUnknownHold();
    hold_.begin(cursor_.read());

    for (const Loaded::Row& row : state->cache) cacheEntry(row.device, row.counter, row.kind, row.plaintext);
    cacheDirty_ = false;
    loaded_ = true;

    // The list as the devices controller holds it now; then whatever came meanwhile.
    if (deviceIds_) {
        const QStringList ids = deviceIds_();
        if (!ids.isEmpty()) onDeviceList(ids);
    }

    // Who else wrote, as a recovery's keyring or a link said it before this start.
    if (seedAccount_ == accountId_)
        for (const Gate::Seed& seed : std::as_const(seeds_)) applySeed(seed);
    seeds_.clear();
    seedAccount_.clear();
    const QList<std::function<void()>> calls = std::exchange(preload_, {});
    for (const auto& call : calls) call();
    emit stateChanged();
    goOnline();
}

void SyncLogController::whenLoaded(std::function<void()> call) {
    if (preload_.size() < 4096) preload_.append(std::move(call));
}

QJsonObject SyncLogController::stateJson() const {
    QJsonArray peers;
    for (const QString& p : boot_.peersDone) peers.append(p);
    QJsonArray unreadJson;
    for (auto it = unreadable_.constBegin(); it != unreadable_.constEnd(); ++it)
        unreadJson.append(QJsonArray{ static_cast<double>(it.key()), static_cast<double>(it.value()) });
    QJsonArray absentJson;
    for (const quint32 version : absentSkv_) absentJson.append(static_cast<double>(version));

    // Everything but the three large parts, which saveNow() adds on its worker.
    return QJsonObject{
        { "v", kStateVersion }, { "dev", deviceId_ }, { "cursor", static_cast<double>(cursor_.saved()) },
        { "clock", clock_.last().isValid() ? QJsonValue(clock_.last().toJson()) : QJsonValue() },
        { "enabled", enabled_ }, { "known", known_ },
        { "used", static_cast<double>(used_) }, { "cap", static_cast<double>(cap_) },
        { "snapBytes", static_cast<double>(snapBytes_) }, { "logBytes", static_cast<double>(logBytes_) },
        { "lastOnline", static_cast<double>(lastOnlineMs_) }, { "gate", gate_.toJson() },
        { "sysOff", sysOff_.isValid() ? QJsonValue(sysOff_.toJson()) : QJsonValue() },
        { "boot", QJsonObject{ { "items", boot_.items }, { "messages", boot_.messages }, { "peers", peers } } },
        { "unread", unreadJson }, { "absent", absentJson },
    };
}

void SyncLogController::scheduleSave() {
    if (active_ && loaded_ && !saveTimer_->isActive()) saveTimer_->start();
}

void SyncLogController::saveNow(bool wait) {
    if (!active_ || !loaded_ || masterKey_.isEmpty() || testState_) return;
    saveTimer_->stop();

    // The containers are shared, not copied: the worker makes the JSON and writes it.
    const QString path = statePath();
    const QByteArray key = masterKey_;
    const auto write = [path, key, chain = chain_, writer = writer_, ledger = ledger_, base = stateJson()] {
        QJsonObject obj = base;
        obj["chain"] = chain.toJson();
        obj["writer"] = writer.toJson();
        obj["ledger"] = ledger.toJson();
        QByteArray plain = QJsonDocument(obj).toJson(QJsonDocument::Compact);
        bool ok = true;
        try {
            SealedFiles::writeJsonAtomically(path, SealedFiles::seal(key, plain));
        } catch (const std::exception& e) {
            qWarning() << "Sync: the state could not be written:" << e.what();
            ok = false;
        }
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        return ok;
    };

    if (wait) {
        write();
        return;
    }
    if (saving_) {
        saveAgain_ = true;
        return;
    }
    saving_ = true;
    runWorker<bool>(write, [this](bool) {
        saving_ = false;
        if (saveAgain_) {
            saveAgain_ = false;
            scheduleSave();
        }
    });
}

void SyncLogController::scheduleCacheSave() {
    cacheDirty_ = true;
    if (active_ && loaded_ && !cacheTimer_->isActive()) cacheTimer_->start();
}

void SyncLogController::saveCache(bool wait) {
    if (!active_ || !loaded_ || masterKey_.isEmpty() || !cacheDirty_ || testState_) return;
    if (cacheSaving_ && !wait) {
        cacheTimer_->start();
        return;
    }
    cacheTimer_->stop();
    cacheDirty_ = false;

    // Shared, not copied: the worker lays the entries out, oldest first, and writes them.
    const QString path = cachePath();
    const QByteArray key = masterKey_;
    const auto write = [path, key, dev = deviceId_, cache = cache_, order = cacheOrder_] {
        QJsonArray entries;
        for (const auto& [device, counter] : order) {
            const auto it = cache.constFind(device);
            if (it == cache.constEnd() || !it->contains(counter)) continue;
            const Cached& c = it->value(counter);
            entries.append(QJsonArray{ device, static_cast<double>(counter), static_cast<int>(c.kind), b64(c.plaintext) });
        }
        QByteArray plain = QJsonDocument(QJsonObject{ { "v", 1 }, { "dev", dev }, { "e", entries } }).toJson(QJsonDocument::Compact);
        try {
            SealedFiles::writeJsonAtomically(path, SealedFiles::seal(key, plain));
        } catch (const std::exception& e) {
            qWarning() << "Sync: the entries kept for siblings could not be written:" << e.what();
        }
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        return true;
    };

    if (wait) {
        write();
        return;
    }
    cacheSaving_ = true;
    runWorker<bool>(write, [this](bool) { cacheSaving_ = false; });
}

void SyncLogController::cacheEntry(const QString& device, quint64 counter, Kind kind, const QByteArray& plaintext) {
    if (plaintext.isEmpty() || counter == 0 || plaintext.size() > kCacheBytes / 4) return;
    QMap<quint64, Cached>& entries = cache_[device];
    if (entries.contains(counter)) {
        // A whole entry takes the place of its stub, never the other way round.
        if (entries.value(counter).kind != Kind::Tombstone || kind == Kind::Tombstone) return;
        cacheBytes_ -= entries.value(counter).plaintext.size();
    } else {
        cacheOrder_.append({ device, counter });
    }
    entries.insert(counter, { kind, plaintext });
    cacheBytes_ += plaintext.size();

    while (cacheBytes_ > kCacheBytes && !cacheOrder_.isEmpty()) {
        const auto [d, c] = cacheOrder_.takeFirst();
        auto it = cache_.find(d);
        if (it == cache_.end()) continue;
        cacheBytes_ -= it->value(c).plaintext.size();
        it->remove(c);
        if (it->isEmpty()) cache_.erase(it);
    }
    scheduleCacheSave();
}

// --- Helpers ---

network::SyncAdapter::Context SyncLogController::context() const {
    return { accountId_, masterKey_, QString::number(ownUserId()) };
}

quint64 SyncLogController::ownUserId() const {
    return session_->user().userId();
}

QByteArray SyncLogController::serverKey() const {
    return socketManager_->currentServerIdentityKey();
}

AccountKeys::Keys SyncLogController::keys() const {
    try {
        return AccountKeys::load(accountId_, masterKey_);
    } catch (const std::exception& e) {
        qWarning() << "Sync: the account keys could not be read:" << e.what();
        return {};
    }
}

bool SyncLogController::online() const {
    return active_ && linked_ && socketManager_->isConnected() && session_->isDmDeviceLinked();
}

void SyncLogController::setKnown(qint64 used, qint64 cap, std::optional<bool> enabled) {
    const bool changed = !known_ || used != used_ || cap != cap_;
    known_ = true;
    used_ = used;
    if (cap > 0) cap_ = cap;
    if (enabled && *enabled != enabled_) noteEnabled(*enabled, false);
    else if (changed) emit stateChanged();
    scheduleSave();
}

void SyncLogController::noteEnabled(bool enabled, bool byThisDevice) {
    if (enabled == enabled_) return;
    enabled_ = enabled;

    if (!enabled) {
        // The server deleted every message entry: the message keys seen in the log are seen no more
        // (deletions stay noted), and message drafts would only be refused.
        ledger_.clearSeen();
        writer_.dropMessageDrafts();
        bootQueue_.clear();
        bootTimer_->stop();

        // Only a sealed record says which holes that left: written by the device that switched,
        // with the heads it had read, then folded with every message dropped.
        if (byThisDevice) {
            QMap<QString, SyncEntry::Head> heads = chain_.heads();
            for (auto it = gate_.removedAt.constBegin(); it != gate_.removedAt.constEnd(); ++it) heads.remove(it.key());
            const QJsonObject record{ { "enabled", false }, { "h", headsJson(heads) } };
            const Hlc t = clock_.tick(nowMs());
            if (writer_.enqueue(SyncEntry::item(sysHistoryKey(), record), t)) {
                ledger_.noteLocal(sysHistoryKey(), t, record);
                sysOff_ = t;
                sysPending_ = true;
            }
            foldDropAll_ = true;
            foldWanted_ = true;
            pump();
        }
    } else {
        // On again: every kept conversation goes to the log again.
        if (byThisDevice) enqueueItem(sysHistoryKey(), QJsonObject{ { "enabled", true } });
        boot_.messages = false;
        boot_.peersDone.clear();
        QTimer::singleShot(0, this, [this] { continueBootstrap(); });
        pump();
    }
    scheduleSave();
    updateGaps();
    emit stateChanged();
}

void SyncLogController::noteSysHistory(const Hlc& t, const QJsonValue& value) {
    if (!value.isObject() || value.toObject().value("enabled").toBool(true)) return;
    if (sysOff_.isValid() && !SyncEntry::wins(t, sysOff_)) return;
    sysOff_ = t;

    // The holes up to the heads the switching device had read were the server's deletion.
    QMap<QString, SyncEntry::Head> heads = headsOf(value);
    for (auto it = gate_.removedAt.constBegin(); it != gate_.removedAt.constEnd(); ++it) heads.remove(it.key());
    chain_.adoptSnapshotHeads(heads);

    // This device's message entries past what it had read went too: they go up again as stubs.
    const quint64 seenOwn = heads.value(deviceId_).c;
    const auto own = cache_.constFind(deviceId_);
    if (own != cache_.constEnd()) {
        for (auto it = own->lowerBound(seenOwn + 1); it != own->constEnd(); ++it) {
            if (it->kind != Kind::Message) continue;
            if (const auto entry = SyncEntry::parse(it->plaintext)) writer_.restub(*entry, Kind::Message, it->plaintext);
        }
    }
    scheduleSave();
    updateGaps();
    pump();
}

void SyncLogController::updateGaps() {
    if (testState_ || !active_ || !loaded_) return;

    // Not while a read is under way: a head heard may run ahead of the page being read.
    if (!readOnce_ || readBusy_) return;

    // Another device's holes; a removed device's never.
    bool open = false;
    const QMap<QString, QList<SyncChain::Range>> gaps = chain_.gaps();
    for (auto it = gaps.constBegin(); it != gaps.constEnd() && !open; ++it)
        open = it.key() != deviceId_ && !gate_.removedAt.contains(it.key()) && !it->isEmpty();

    if (open == gapsVisible_) return;
    gapsVisible_ = open;
    emit gapsChanged(open);
}

// --- Writing ---

void SyncLogController::noteItemsChanged(const QString& within) {
    if (!active_) return;

    // Read again, not from what an adapter kept of the store.
    for (const auto& adapter : adapters_)
        if (within.isEmpty() || within.startsWith(adapter->prefix()) || adapter->prefix().startsWith(within)) adapter->invalidate();
    if (!scanWithin_.contains(within)) scanWithin_.append(within);
    scanSoon_->start();
}

void SyncLogController::enqueueItem(const QString& key, const QJsonValue& value) {
    const SyncEntry::Draft draft = SyncEntry::item(key, value);
    if (!draft.isValid()) return;

    // Noted as written only once it is queued: a full queue leaves it for the next scan.
    const Hlc t = clock_.tick(nowMs());
    if (!writer_.enqueue(draft, t)) return;
    ledger_.noteLocal(key, t, value);
}

void SyncLogController::enqueueMessage(const SyncEntry::Draft& draft, const QStringList& pins) {
    if (!draft.isValid()) return;
    const Hlc t = clock_.tick(nowMs());
    if (!writer_.enqueue(draft, t, pins)) {
        qWarning() << "Sync: the queue is full; a message entry waits for the next bootstrap";
        boot_.messages = false;
        boot_.peersDone.clear();
        return;
    }
    // An edit is decided by its clock, as an item is; a message or a deletion is once.
    const auto family = SyncKeys::family(draft.key);
    if (family == SyncKeys::Family::Edit) ledger_.noteLocal(draft.key, t, draft.value);
    else ledger_.markSeen(draft.key);
    if (family == SyncKeys::Family::Del) ledger_.markRemoved(network::SyncSnapshot::messageKeyOf(draft.key));
}

void SyncLogController::scanItems(const QString& within) {
    // Not before the log was read once: on a first start what the log says wins.
    if (!active_ || !loaded_ || !readOnce_) {
        if (active_ && !scanWithin_.contains(within)) scanWithin_.append(within);
        return;
    }

    const network::SyncAdapter::Context ctx = context();
    for (const auto& adapter : adapters_) {
        QString prefix = adapter->prefix();
        if (within.isEmpty()) {
            if (!adapter->scanned()) continue;
        } else if (within.startsWith(prefix)) {
            prefix = within;
        } else if (!prefix.startsWith(within)) {
            continue;
        }

        const QMap<QString, QJsonValue> items = adapter->items(ctx, prefix);
        for (const auto& [key, value] : ledger_.changes(prefix, items)) enqueueItem(key, value);
    }
    scheduleSave();
    pump();
}

QStringList SyncLogController::pinsOf(const QString& body) {
    QStringList ids;
    const auto add = [&ids](const QString& id) {
        if (model::ids::isDeviceId(id) && !ids.contains(id) && ids.size() < syncwire::kMaxEntryPins) ids << id;
    };
    for (const auto& a : utils::MessageMarkup::attachments(body)) add(a.id);
    for (const auto& f : utils::MessageMarkup::files(body)) {
        add(f.id);
        add(f.posterId);
    }
    add(utils::MessageMarkup::linkPreview(body).imageId);
    return ids;
}

void SyncLogController::onMessageKept(const QString& peerUserId, const QString& messageId, bool own, const QString& body,
                                      qint64 timestampMs) {
    if (!active_) return;
    if (!loaded_) {
        whenLoaded([=] { onMessageKept(peerUserId, messageId, own, body, timestampMs); });
        return;
    }
    if (!enabled_ || !hooks_.keptBoth || !hooks_.keptBoth(peerUserId)) return;

    const QString key = SyncKeys::msg(peerUserId, messageId);
    if (key.isEmpty() || ledger_.seen(key) || ledger_.removed(key)) return;

    const QJsonObject record{ { "own", own }, { "body", body }, { "ts", static_cast<double>(timestampMs) } };
    enqueueMessage(SyncEntry::message(peerUserId, messageId, record), pinsOf(body));
    scheduleSave();
    pump();
}

void SyncLogController::onMessageEditKept(const QString& peerUserId, const QString& messageId, const QString& body) {
    if (!active_) return;
    if (!loaded_) {
        whenLoaded([=] { onMessageEditKept(peerUserId, messageId, body); });
        return;
    }
    if (!enabled_ || !hooks_.keptBoth || !hooks_.keptBoth(peerUserId)) return;
    enqueueMessage(SyncEntry::edit(peerUserId, messageId, body, nowMs()), {});
    scheduleSave();
    pump();
}

void SyncLogController::onMessageRemovalKept(const QString& peerUserId, const QString& messageId) {
    if (!active_) return;
    if (!loaded_) {
        whenLoaded([=] { onMessageRemovalKept(peerUserId, messageId); });
        return;
    }

    // Deleted here: no copy from a snapshot or a sibling brings it back, whatever the switch says.
    ledger_.markRemoved(SyncKeys::msg(peerUserId, messageId));
    ledger_.dropEdit(SyncKeys::edit(peerUserId, messageId));
    scheduleSave();
    if (!enabled_ || !hooks_.keptBoth || !hooks_.keptBoth(peerUserId)) return;

    const QString key = SyncKeys::del(peerUserId, messageId);
    if (key.isEmpty() || ledger_.seen(key)) return;
    enqueueMessage(SyncEntry::removal(peerUserId, messageId, nowMs()), {});
    scheduleSave();
    pump();
}

void SyncLogController::pump() {
    // Not before a first read: a device whose state was lost takes its head from the log first.
    if (!online() || !loaded_ || !readOnce_ || appendSlot_ != Slot::None) return;
    if (fold_ == FoldPhase::Committing || nowMs() < holdUntilMs_) return;
    if (!writer_.hasWork()) return;

    AccountKeys::Keys k = keys();
    if (!k.isValid()) return;

    const QList<SyncWriter::Out> frame = writer_.takeFrame(enabled_, syncwire::kMaxAppendEntries, syncwire::kMaxAppendBytes,
                                                           syncwire::kMaxAppendPins);
    if (frame.isEmpty()) return;

    // Sealed now, under the newest SK; tagged under it too, so a removed device cannot map new tags.
    const QByteArray tagKey = SyncCrypto::tagKey(k.sk);
    const QByteArray server = serverKey();
    const quint64 user = ownUserId();
    QList<syncwire::AppendEntry> entries;
    for (const SyncWriter::Out& out : frame) {
        syncwire::AppendEntry e;
        e.skv = k.version;
        e.tag = SyncCrypto::tag(tagKey, out.tagKey);
        e.once = out.once;
        e.kind = out.kind;
        e.blob = SyncCrypto::seal(k.sk, { server, user, k.version, e.tag, out.kind }, out.plaintext);
        e.pins = out.pins;
        if (e.blob.isEmpty() || e.tag.isEmpty()) {
            qWarning() << "Sync: an entry could not be sealed";
            writer_.requeueInFlight();
            k.wipe();
            synapsys::crypto::zeroShared(tagKey);
            return;
        }
        entries.append(e);
    }
    k.wipe();
    synapsys::crypto::zeroShared(tagKey);

    if (!socketManager_->sendSyncFrame(MAGIC_SYNC_APPEND, syncwire::appendRequest(entries))) {
        writer_.requeueInFlight();
        return;
    }
    appendSlot_ = Slot::Writer;

    // The counters now out are kept before an answer can come: a crash never hands one out twice.
    saveNow(false);
}

void SyncLogController::onAppendAnswer(const QJsonObject& obj) {
    const syncwire::AppendAnswer answer = syncwire::parseAppendAnswer(obj);

    // Refused whole: as it was, later. A frame the server could not read is a failed send, not a reason
    // to give its entries up.
    if (!answer.refusal.error.isEmpty()) {
        const QString& e = answer.refusal.error;
        if (e == QLatin1String("INVALID_FORMAT")) qWarning() << "Sync: the server could not read a frame of entries; it goes again later";
        writer_.requeueInFlight();
        const int seconds = std::max(1, answer.refusal.retryAfterSeconds > 0 ? answer.refusal.retryAfterSeconds : 30);
        holdUntilMs_ = nowMs() + seconds * 1000LL;
        retryTimer_->start(seconds * 1000);
        scheduleSave();
        return;
    }
    setKnown(answer.used, answer.cap, answer.enabled);

    QList<SyncWriter::Result> results;
    for (const syncwire::AppendResult& r : answer.results) results.append({ r.seq, r.error });
    const SyncWriter::Settled settled = writer_.settle(results);

    // Stored: this device's chain moves on, and the whole entry is kept for a sibling.
    for (const SyncWriter::Out& out : settled.stored) {
        chain_.apply(deviceId_, out.entry.counter, out.entry.prev, out.link);
        cacheEntry(deviceId_, out.entry.counter, out.full.isEmpty() ? out.kind : out.fullKind,
                   out.full.isEmpty() ? out.plaintext : out.full);
        if (sysPending_ && out.entry.key == sysHistoryKey()) sysPending_ = false;
    }
    if (!settled.stored.isEmpty()) headTimer_->start();
    if (settled.disabled) noteEnabled(false, false);
    if (settled.retry) {
        holdUntilMs_ = nowMs() + kHoldMs;
        retryTimer_->start(static_cast<int>(kHoldMs));
    }
    if (settled.logFull) {
        foldWanted_ = true;
        startFold(false, -1);
    } else if (foldDropAll_ && !sysPending_) {
        maybeFold();
    }

    scheduleSave();
    pump();
}

// --- Reading ---

void SyncLogController::read() {
    if (!online() || !loaded_) {
        readAgain_ = true;
        return;
    }

    // A catch-up runs beside it: the chains sort out what comes twice.
    if (readBusy_ || readSlot_ != Slot::None || fold_ == FoldPhase::Reading) {
        readAgain_ = true;
        return;
    }

    readAgain_ = false;
    readBusy_ = true;
    if (!socketManager_->sendSyncFrame(MAGIC_SYNC_READ, syncwire::readRequest(cursor_.read()))) {
        readBusy_ = false;
        readAgain_ = true;
        return;
    }
    readSlot_ = Slot::Reader;
}

void SyncLogController::onReadAnswer(const QJsonObject& obj) {
    const syncwire::ReadAnswer answer = syncwire::parseReadAnswer(obj);
    if (!answer.refusal.error.isEmpty()) {
        readBusy_ = false;
        readAgain_ = true;
        retryTimer_->start(std::max(1, answer.refusal.retryAfterSeconds > 0 ? answer.refusal.retryAfterSeconds : 30) * 1000);
        return;
    }
    if (answer.malformed > 0) qWarning() << "Sync:" << answer.malformed << "rows of the log did not read";

    setKnown(answer.used, answer.cap, answer.enabled);

    // Nothing handed over: on to where the server looked (rows it left out are gaps); no further, no more.
    if (answer.entries.isEmpty()) {
        readMore_ = answer.more && answer.upto > cursor_.read();
        queueOpened({}, answer.upto);
        checkPageDone();
        return;
    }
    readMore_ = answer.more;
    const qint64 upto = answer.upto;

    // The first whole read since start: how far, by bytes of what the server says it holds.
    if (!readOnce_) {
        for (const syncwire::ReadEntry& row : answer.entries) readBytes_ += row.blob.size();
        emit readProgress(readBytes_, used_);
    }
    openEntries(answer.entries, [this, upto](QList<Opened> opened) {
        queueOpened(std::move(opened), upto);
        checkPageDone();
    });
}

void SyncLogController::openEntries(const QList<syncwire::ReadEntry>& rows, std::function<void(QList<Opened>)> done) {
    const QHash<quint32, QList<QByteArray>> sks = sksFor(rows);
    const QByteArray server = serverKey();
    const quint64 user = ownUserId();
    const auto cancel = cancel_;
    opening_ = true;
    runWorker<QList<Opened>>([rows, sks, server, user, cancel] {
        QList<Opened> out;
        out.reserve(rows.size());
        for (const syncwire::ReadEntry& row : rows) {
            if (cancel->load()) break;
            out.append(openRow(row, sks.value(row.skv), server, user));
        }
        wipeSks(sks);
        return out;
    }, [this, done = std::move(done)](QList<Opened> opened) {
        opening_ = false;
        done(std::move(opened));
    });
}

void SyncLogController::queueOpened(QList<Opened> opened, qint64 upto) {
    // Written by a device on no list this device has seen: the list first (it may be new), then the page.
    // A snapshot page is no writer's alone: who folded it does not matter.
    if (refreshDevices_ && !listAsked_) {
        for (const Opened& o : opened) {
            if (o.rejected || o.page || gate_.listed.contains(o.device) || hold_.holds(o.device)) continue;
            stashed_ = opened;
            stashedUpto_ = upto;
            listAsked_ = true;
            listTimer_->start();
            refreshDevices_();
            return;
        }
    }
    listAsked_ = false;
    noteUnreadable(opened);

    const qint64 now = nowMs();
    for (Opened& o : opened) {
        cursor_.noteRead(o.seq);

        // About where the newest SK came into use, when that was before this device held it.
        gate_.noteRow(o.skv, o.seq);

        // A page is the account's by its SK and tag, whoever folded it; an entry by its writer.
        if (!o.rejected) {
            const Gate::Verdict v = o.page ? gate_.judgePage(o.device, o.seq, o.skv)
                                           : gate_.judge(o.device, o.seq, o.skv, o.entry ? &o.entry->hlc : nullptr, now);

            // A writer on no list, met in the first read from seq 0: held to its end (a seed may name it).
            if (v == Gate::Verdict::Unknown && !o.page && hold_.hold(o.seq, o.device)) {
                cursor_.setHeld(hold_.firstSeq());
                held_.insert(o.seq, o);
                continue;
            }
            o.ahead = v == Gate::Verdict::Ahead;
            o.rejected = v != Gate::Verdict::Counts && !o.ahead;
        }

        // A page: its records one by one, then what it says of its snapshot. The first page of another
        // compaction holds the saved cursor below it from now, so a save between its records never passes it.
        if (o.page && !o.rejected) {
            if (o.page->compactionId != snapQueued_) {
                snapQueued_ = o.page->compactionId;
                snapQueuedSeq_ = o.seq;
                cursor_.setOpenSnapshot(o.seq);
            }
            for (const auto& [key, record] : o.page->records) {
                Applying a;
                a.type = Applying::Type::Record;
                a.seq = o.seq;
                a.key = key;
                a.t = record.t;
                a.value = record.value;
                applying_.push_back(std::move(a));
            }
            Applying done;
            done.type = Applying::Type::PageDone;
            done.seq = o.seq;
            done.opened = o;
            done.opened.page->records.clear();
            applying_.push_back(std::move(done));
            continue;
        }

        Applying a;
        a.type = Applying::Type::Entry;
        a.seq = o.seq;
        a.opened = std::move(o);
        applying_.push_back(std::move(a));
    }

    // As far as the server looked; whatever it left out stays missing in its writer's chain.
    if (upto > cursor_.read()) {
        cursor_.noteRead(upto);
        Applying a;
        a.type = Applying::Type::Cursor;
        a.seq = upto;
        applying_.push_back(std::move(a));
    }
    if (!draining_) QTimer::singleShot(0, this, [this] { drain(); });
}

void SyncLogController::queueSibling(const QList<Opened>& opened) {
    const qint64 now = nowMs();
    for (const Opened& o : opened) {
        Applying a;
        a.type = Applying::Type::Entry;
        a.opened = o;
        if (!o.rejected) {
            const Gate::Verdict v = gate_.judge(o.device, 0, 0, o.entry ? &o.entry->hlc : nullptr, now);
            a.opened.ahead = v == Gate::Verdict::Ahead;
            a.opened.rejected = v != Gate::Verdict::Counts && !a.opened.ahead;
        }
        applying_.push_back(std::move(a));
    }
    if (!draining_) QTimer::singleShot(0, this, [this] { drain(); });
}

void SyncLogController::takePage(const Opened& o) {
    const network::SyncSnapshot::Page& page = *o.page;

    // Another compaction's: the pages held of an older one were replaced (the cursor was held when it was queued).
    if (snap_.compactionId != page.compactionId) {
        snap_ = SnapGroup();
        snap_.compactionId = page.compactionId;
        snap_.firstSeq = o.seq;
    }
    snap_.seen.insert(page.index);
    snap_.bytes += o.blobBytes;
    if (page.index == 0) {
        snap_.haveHead = true;
        snap_.heads = page.heads;
        snap_.runs = page.runs;
    }
    if (page.count > 0) snap_.count = page.count;
    if (snap_.count == 0 || !snap_.haveHead || snap_.seen.size() < snap_.count) return;
    for (int i = 0; i < snap_.count; ++i)
        if (!snap_.seen.contains(i)) return;

    // Every page applied: each chain continues from its heads, the holes it lacked stay open.
    flushMessages();
    for (auto it = gate_.removedAt.constBegin(); it != gate_.removedAt.constEnd(); ++it) {
        snap_.heads.remove(it.key());
        snap_.runs.remove(it.key());
    }
    chain_.adoptSnapshot(snap_.heads, snap_.runs);

    // Rows below the snapshot are folded and gone from the log: nothing of them is waited for.
    while (!unreadable_.isEmpty() && unreadable_.firstKey() < snap_.firstSeq) unreadable_.erase(unreadable_.begin());
    snapBytes_ = snap_.bytes;
    logBytes_ = snap_.bytes;

    // The cursor is free again, unless a later compaction's pages are queued behind these.
    const bool later = snapQueued_ != snap_.compactionId;
    cursor_.setOpenSnapshot(later ? snapQueuedSeq_ : 0);
    if (!later) {
        snapQueued_.clear();
        snapQueuedSeq_ = 0;
    }
    snap_ = SnapGroup();
}

int SyncLogController::batchedMessages() const {
    int n = 0;
    for (const QList<Message>& list : messageBatch_) n += static_cast<int>(list.size());
    return n;
}

void SyncLogController::drain() {
    if (draining_ || !active_) return;
    draining_ = true;

    // A slice: short, and never more messages than the conversations take at once.
    QElapsedTimer slice;
    slice.start();
    int batched = batchedMessages();
    while (!applying_.empty() && slice.elapsed() < kSliceMs && batched < kFlushAt) {
        Applying a = std::move(applying_.front());
        applying_.pop_front();

        switch (a.type) {
            case Applying::Type::Entry:
                applyEntry(a.opened);
                break;
            case Applying::Type::Record:
                if (Gate::inTime(a.t, nowMs())) clock_.merge(a.t, nowMs());
                if (a.key == sysHistoryKey()) noteSysHistory(a.t, a.value);
                applyValue(a.key, a.t, a.value);
                break;
            case Applying::Type::PageDone:
                takePage(a.opened);
                break;
            case Applying::Type::Cursor:
                break;
        }
        if (a.seq > 0) cursor_.noteApplied(a.seq);
        if (a.type == Applying::Type::Record || a.type == Applying::Type::Entry) batched = batchedMessages();
    }
    flushMessages();
    draining_ = false;

    if (!applying_.empty()) {
        QTimer::singleShot(0, this, [this] { drain(); });
        return;
    }
    scheduleSave();
    checkPageDone();

    // The rows held through the first read are in: it settles now.
    if (replayingHeld_ && applying_.empty() && !readBusy_) {
        replayingHeld_ = false;
        readSettled();
    }
}

void SyncLogController::applyEntry(const Opened& o) {
    if (o.seq > 0) logBytes_ += o.blobBytes;
    if (o.rejected || !o.entry) return;
    const SyncEntry& e = *o.entry;

    // A removed device's entry from before its removal: its content, without a chain to wait on.
    if (gate_.removedAt.contains(e.device)) {
        if (o.kind == Kind::Tombstone || o.ahead) return;
        clock_.merge(e.hlc, nowMs());
        applyValue(e.key, e.hlc, e.value);
        return;
    }

    const SyncChain::Result r = chain_.apply(e.device, e.counter, e.prev, o.link);
    if (r == SyncChain::Result::Duplicate || r == SyncChain::Result::Rejected) {
        // A whole entry from a sibling where the log had only its stub: the content is new here.
        if (r == SyncChain::Result::Duplicate && o.seq == 0 && o.kind != Kind::Tombstone && !o.ahead) {
            clock_.merge(e.hlc, nowMs());
            if (e.key == sysHistoryKey()) noteSysHistory(e.hlc, e.value);
            applyValue(e.key, e.hlc, e.value);
        }
        return;
    }

    // Stamped too far ahead: its link counts (no hole), its content and clock do not; a sibling gets its stub.
    if (o.ahead) {
        if (o.kind == Kind::Tombstone) cacheEntry(e.device, e.counter, Kind::Tombstone, o.plaintext);
        else cacheEntry(e.device, e.counter, Kind::Tombstone, SyncLink::stubOf(e).serialize());
        return;
    }

    clock_.merge(e.hlc, nowMs());
    cacheEntry(e.device, e.counter, o.kind, o.plaintext);
    if (o.kind == Kind::Tombstone) return;
    if (e.key == sysHistoryKey()) noteSysHistory(e.hlc, e.value);
    applyValue(e.key, e.hlc, e.value);
}

void SyncLogController::applyValue(const QString& key, const Hlc& t, const QJsonValue& value) {
    const auto family = SyncKeys::family(key);
    if (!family) return;

    // Messages: into the conversations, never unread.
    if (SyncKeys::isMessageFamily(*family)) {
        const auto ref = SyncKeys::messageRef(key);
        if (!ref) return;
        const QString msgKey = SyncKeys::msg(ref->peerUserId, ref->messageId);

        // Deleted already (here, or by a deletion read before): no copy brings it back.
        if (*family == SyncKeys::Family::Msg) {
            if (ledger_.removed(msgKey)) return;
            ledger_.markSeen(key);
            const QJsonObject r = value.toObject();
            Message m{ ref->messageId, r.value("own").toBool(), r.value("body").toString(),
                       static_cast<qint64>(r.value("ts").toDouble()) };
            if (!m.body.isEmpty() && m.timestampMs > 0) messageBatch_[ref->peerUserId].append(m);
            return;
        }

        // An edit or a deletion after its message: whatever waits for the conversation goes first.
        flushMessages();
        if (*family == SyncKeys::Family::Edit) {
            if (ledger_.removed(msgKey)) return;
            const auto held = ledger_.item(key);
            if (held && !SyncEntry::wins(t, held->t)) return;

            // Its message not here yet: held, and the ledger not told, until it comes.
            if (hooks_.edit && hooks_.edit(ref->peerUserId, ref->messageId, value.toObject().value("body").toString())) {
                ledger_.offer(key, t, value);
                ledger_.dropEdit(key);
            } else {
                ledger_.holdEdit(key, t, value);
            }
            return;
        }
        ledger_.markSeen(key);
        ledger_.markRemoved(msgKey);
        ledger_.dropEdit(SyncKeys::edit(ref->peerUserId, ref->messageId));
        if (hooks_.removal) hooks_.removal(ref->peerUserId, ref->messageId);
        return;
    }

    if (!ledger_.offer(key, t, value)) return;
    if (*family == SyncKeys::Family::Sys) return;   // the switch record: its heads were taken already
    network::SyncAdapter* adapter = network::adapterFor(adapters_, key);
    if (!adapter) return;
    if (adapter->apply(context(), key, value)) return;

    // Not taken here (a later read position, other keys pinned): what the store holds stays
    // its own, without being sent back as a change.
    const QJsonValue held = adapter->items(context(), key).value(key, QJsonValue(QJsonValue::Null));
    ledger_.noteLocal(key, t, held);
}

void SyncLogController::flushMessages() {
    if (messageBatch_.isEmpty()) return;
    const QHash<QString, QList<Message>> batch = std::exchange(messageBatch_, {});
    if (!hooks_.adopt) return;
    for (auto it = batch.constBegin(); it != batch.constEnd(); ++it) {
        hooks_.adopt(it.key(), it.value());

        // An edit that came before its message goes now.
        if (ledger_.heldEdits() == 0 || !hooks_.edit) continue;
        for (const Message& m : it.value()) {
            const QString editKey = SyncKeys::edit(it.key(), m.id);
            const auto held = ledger_.heldEdit(editKey);
            if (!held) continue;
            const auto [t, value] = *held;
            if (hooks_.edit(it.key(), m.id, value.toObject().value("body").toString())) {
                ledger_.offer(editKey, t, value);
                ledger_.dropEdit(editKey);
            }
        }
    }
}

void SyncLogController::checkPageDone() {
    if (!readBusy_ || readSlot_ == Slot::Reader || opening_ || draining_ || !applying_.empty() || !stashed_.isEmpty()) return;
    readBusy_ = false;
    if (readMore_ || readAgain_) {
        readMore_ = false;
        read();
        return;
    }
    readSettled();
}

void SyncLogController::readSettled() {
    // The rows held through the first read from seq 0: taken now when their writer is known by then.
    if (!readOnce_ && hold_.active() && releaseHeld()) return;

    const bool first = !readOnce_;
    readOnce_ = true;

    // Seeded writers with no removal known and not on the list: removed where this read ended.
    if (first) {
        for (const QString& id : std::exchange(seedOpen_, {}))
            if (!gate_.current.contains(id)) noteRemoved(id);
    }
    if (first) {
        emit readProgress(std::max(readBytes_, used_), used_);
        emit firstReadDone();
    }

    // The log holds more of this device's entries than its state says (lost, or an unclean exit):
    // it writes on from there, and what it had sealed goes again under new counters.
    // The highest counter read counts, past holes too, so none below it is handed out again.
    if (first) {
        const SyncEntry::Head logged = chain_.highest(deviceId_);
        if (logged.c > writer_.head().c && writer_.catchUp(logged)) qInfo() << "Sync: this device's head taken from the log";
    }

    updateGaps();
    if (!boot_.items) {
        boot_.items = true;
        scanWithin_.removeAll(QString());
        scanItems(QString());
    }
    if (!scanWithin_.isEmpty()) scanSoon_->start();
    continueBootstrap();
    maybeFold();
    pump();
    if (rewindWanted_) rewindToUnreadable();
}

bool SyncLogController::releaseHeld() {
    const network::SyncUnknownHold::Outcome outcome = hold_.end(gate_);
    cursor_.setHeld(0);
    if (!outcome.dropped.isEmpty())
        qInfo() << "Sync:" << outcome.dropped.size() << "row(s) of writers on no list were not taken";

    // Judged again, now that a seed may name their writer; applied after everything read before.
    const qint64 now = nowMs();
    bool queued = false;
    for (const qint64 seq : outcome.taken) {
        const auto it = held_.constFind(seq);
        if (it == held_.constEnd()) continue;
        Applying a;
        a.type = Applying::Type::Entry;
        a.seq = seq;
        a.opened = *it;
        const Gate::Verdict v = gate_.judge(a.opened.device, seq, a.opened.skv, a.opened.entry ? &a.opened.entry->hlc : nullptr, now);
        a.opened.ahead = v == Gate::Verdict::Ahead;
        a.opened.rejected = v != Gate::Verdict::Counts && !a.opened.ahead;
        applying_.push_back(std::move(a));
        queued = true;
    }
    held_.clear();
    if (!queued) return false;

    if (!outcome.taken.isEmpty()) qInfo() << "Sync:" << outcome.taken.size() << "row(s) held for their writer taken";
    replayingHeld_ = true;
    if (!draining_) QTimer::singleShot(0, this, [this] { drain(); });
    return true;
}

void SyncLogController::noteUnreadable(const QList<Opened>& opened) {
    const qint64 now = nowMs();
    QSet<quint32> lacking;
    for (const Opened& o : opened) {
        if (o.seq <= 0) continue;
        if (!o.unopened) {
            unreadable_.remove(o.seq);
            continue;
        }

        // Since when, for the week's rule (a fold goes over it then); and which SKs a sibling may hold.
        if (!unreadable_.contains(o.seq) && unreadable_.size() < kMaxUnreadable) unreadable_.insert(o.seq, now);
        if (o.missingSk && o.rowSkv >= 1) lacking.insert(o.rowSkv);
    }

    for (const quint32 version : lacking) {
        if (keysAsked_.contains(version) || !ownControlSender_) continue;
        keysAsked_.insert(version);
        qInfo() << "Sync: entries under a sync key this device lacks (version" << version << "); asking the other devices";
        ownControlSender_(utils::DmControl::encodeKeysNeed(version));
    }
    scheduleSave();
}

void SyncLogController::onKeysAbsent(quint32 version) {
    if (!active_ || version == 0 || absentSkv_.contains(version) || absentSkv_.size() >= kMaxAbsent) return;
    absentSkv_.insert(version);
    qInfo() << "Sync: another device holds no sync key of version" << version << "either";
    scheduleSave();
}

void SyncLogController::onKeysChanged() {
    if (!active_ || unreadable_.isEmpty()) return;
    rewindWanted_ = true;
    rewindToUnreadable();
}

void SyncLogController::rewindToUnreadable() {
    if (!rewindWanted_ || !online() || !loaded_) return;
    if (readBusy_ || opening_ || draining_ || !applying_.empty() || readSlot_ != Slot::None) return;
    rewindWanted_ = false;
    if (unreadable_.isEmpty()) return;

    // From just before the first that did not open: what opened already comes again as duplicates.
    const qint64 from = unreadable_.firstKey() - 1;
    if (from >= cursor_.read()) return;
    qInfo() << "Sync: reading the log again from seq" << from + 1 << "with the keys that came";
    cursor_.restore(from);
    snap_ = SnapGroup();
    snapQueued_.clear();
    snapQueuedSeq_ = 0;
    read();
}

// --- Bootstrap ---

void SyncLogController::continueBootstrap() {
    if (!active_ || !readOnce_ || bootLoading_ || !bootQueue_.isEmpty() || !hooks_.keptPeers) return;
    if (boot_.messages) return;

    QString next;
    for (const QString& peer : hooks_.keptPeers())
        if (!boot_.peersDone.contains(peer)) {
            next = peer;
            break;
        }
    if (next.isEmpty()) {
        boot_.messages = true;
        scheduleSave();
        return;
    }

    // The conversation's DM pins are items: logged whatever the switch says.
    bootPeer_ = next;
    scanItems(QStringLiteral("pin:%1:").arg(next));
    if (!enabled_) {
        boot_.peersDone << next;
        bootPeer_.clear();
        QTimer::singleShot(0, this, [this] { continueBootstrap(); });
        return;
    }

    // Its history, read from disk on a worker once everything held is written.
    bootLoading_ = true;
    const QString account = accountId_;
    const QByteArray key = masterKey_;
    const QString own = QString::number(ownUserId());
    const quint64 generation = generation_;
    network::DmHistoryStore::whenDurable(this, [this, account, key, own, next, generation](bool) {
        if (generation != generation_ || !active_) return;
        runWorker<QList<Message>>([account, key, own, next] {
            QList<Message> out;
            try {
                for (const auto& r : network::DmHistoryStore::loadFromDisk(account, next, key)) {
                    if (!r.event.isEmpty() || r.id.isEmpty() || r.plaintext.isEmpty()) continue;
                    out.append({ r.id, r.fromUserId == own, r.plaintext, r.timestampMs });
                }
            } catch (const std::exception& e) {
                qWarning() << "Sync: a history could not be read for the log:" << e.what();
            }
            return out;
        }, [this, next](QList<Message> messages) {
            bootLoading_ = false;
            bootQueue_ = messages;
            bootPeer_ = next;
            if (bootQueue_.isEmpty()) {
                boot_.peersDone << next;
                bootPeer_.clear();
                scheduleSave();
                QTimer::singleShot(0, this, [this] { continueBootstrap(); });
                return;
            }
            bootTimer_->start();
        });
    });
}

void SyncLogController::bootTick() {
    if (!active_ || !enabled_) {
        bootTimer_->stop();
        bootQueue_.clear();
        return;
    }

    // At most a megabyte a second, and not past half the queue.
    if (writer_.draftBytes() > SyncWriter::kMaxDraftBytes / 2) return;
    qint64 budget = kBootBytesPerSecond * bootTimer_->interval() / 1000;
    while (budget > 0 && !bootQueue_.isEmpty()) {
        const Message m = bootQueue_.takeFirst();
        const QString key = SyncKeys::msg(bootPeer_, m.id);
        if (key.isEmpty() || ledger_.seen(key)) continue;
        const QJsonObject record{ { "own", m.own }, { "body", m.body }, { "ts", static_cast<double>(m.timestampMs) } };
        enqueueMessage(SyncEntry::message(bootPeer_, m.id, record), pinsOf(m.body));
        budget -= 200 + m.body.size();
    }

    if (bootQueue_.isEmpty()) {
        bootTimer_->stop();
        boot_.peersDone << bootPeer_;
        bootPeer_.clear();
        QTimer::singleShot(0, this, [this] { continueBootstrap(); });
    }
    scheduleSave();
    pump();
}

// --- Heads, devices, switch ---

void SyncLogController::onSyncHead(const QString& deviceId, quint64 counter, const QByteArray& hash) {
    if (!active_ || deviceId == deviceId_) return;
    if (!loaded_) {
        whenLoaded([=] { onSyncHead(deviceId, counter, hash); });
        return;
    }

    // Heard only from a device listed now.
    if (!gate_.current.contains(deviceId) || gate_.removedAt.contains(deviceId)) return;
    if (!chain_.learnHead(deviceId, { counter, hash })) return;
    scheduleSave();
    updateGaps();
}

void SyncLogController::noteRemoved(const QString& deviceId) {
    if (deviceId == deviceId_ || gate_.removedAt.contains(deviceId)) return;

    // What it wrote up to what was read counts; nothing later, and its holes are waited for no more.
    gate_.remove(deviceId, cursor_.read());
    chain_.forget(deviceId);
    cache_.remove(deviceId);
    scheduleSave();
}

void SyncLogController::onDeviceRemoved(const QString& deviceId) {
    if (!active_ || deviceId == deviceId_) return;
    if (!loaded_) {
        whenLoaded([=] { onDeviceRemoved(deviceId); });
        return;
    }
    noteRemoved(deviceId);
    updateGaps();
}

void SyncLogController::onDeviceList(const QStringList& deviceIds) {
    if (!active_ || deviceIds.isEmpty()) return;
    if (!loaded_) {
        whenLoaded([=] { onDeviceList(deviceIds); });
        return;
    }

    // Gone from the list since: removed (their chains forgotten). Every id on it is a writer from now on.
    for (const QString& gone : gate_.takeList(deviceIds, deviceId_, cursor_.read())) {
        chain_.forget(gone);
        cache_.remove(gone);
    }
    scheduleSave();
    updateGaps();

    // A page that waited for it: taken now; a writer still on no list does not count.
    if (!stashed_.isEmpty()) {
        listTimer_->stop();
        listAsked_ = true;
        queueOpened(std::exchange(stashed_, {}), stashedUpto_);
        checkPageDone();
    }
}

void SyncLogController::setHistoryEnabled(bool enabled) {
    if (!online() || switching_ || !loaded_) {
        emit stateChanged();
        return;
    }
    switchWanted_ = enabled;
    if (!socketManager_->sendSyncFrame(MAGIC_SYNC_SET_ENABLED, QJsonObject{ { "enabled", enabled } })) {
        emit stateChanged();
        return;
    }
    switching_ = true;
    emit stateChanged();
}

// --- Frames ---

void SyncLogController::onSyncFrame(quint32 magic, const QJsonObject& obj) {
    if (!active_ || !loaded_) return;   // nothing was sent before the state was read

    switch (magic) {
        case MAGIC_SYNC_APPEND_RESPONSE: {
            const Slot owner = appendSlot_;
            appendSlot_ = Slot::None;
            if (owner == Slot::Fold) onFoldAppend(obj);
            else if (owner == Slot::Writer) onAppendAnswer(obj);
            if (fold_ == FoldPhase::Folding) foldStep();
            pump();
            return;
        }
        case MAGIC_SYNC_READ_RESPONSE: {
            const Slot owner = readSlot_;
            readSlot_ = Slot::None;
            if (owner == Slot::Fold) onFoldRead(obj);
            else if (owner == Slot::Reader) onReadAnswer(obj);
            if (fold_ == FoldPhase::Reading) foldRead();
            else if (fold_ == FoldPhase::Folding) foldStep();
            if (readAgain_ && !readBusy_ && readSlot_ == Slot::None) read();
            return;
        }
        case MAGIC_SYNC_APPENDED:
            // Coalesced by the server already; a little more here, behind the page being read. It names the
            // second's last writer, which may be this device when another wrote in the same second: a device
            // that wrote everything in it is not told at all, so every push is read.
            if (model::ids::isDeviceId(obj.value("device").toString())) pushedTimer_->start();
            return;
        case MAGIC_SYNC_COMPACT_BEGIN_RESPONSE:
            onFoldBegin(obj);
            return;
        case MAGIC_SYNC_COMPACT_COMMIT_RESPONSE:
            onFoldCommit(obj);
            return;
        case MAGIC_SYNC_SET_ENABLED_RESPONSE: {
            switching_ = false;
            const syncwire::StateAnswer answer = syncwire::parseStateAnswer(obj);
            if (!answer.refusal.error.isEmpty()) {
                qWarning() << "Sync: the switch was refused:" << answer.refusal.error;
                emit stateChanged();
                return;
            }
            known_ = true;
            used_ = answer.used;
            if (answer.cap > 0) cap_ = answer.cap;
            noteEnabled(answer.enabled.value_or(switchWanted_), true);
            emit stateChanged();
            return;
        }
        case MAGIC_SYNC_PEER_OFFER_RESPONSE:
        case MAGIC_SYNC_PEER_PAIRED:
        case MAGIC_SYNC_PEER_MSG:
        case MAGIC_SYNC_PEER_END:
            onPeerFrame(magic, obj);
            return;
        default:
            return;
    }
}

void SyncLogController::onRefusal(const QString& code, const QJsonObject& obj) {
    if (!active_) return;

    // A sync frame the dispatcher refused before its handler saw it: its slot is free again.
    bool ok = false;
    const quint32 refused = obj.value("refused").toString().toUInt(&ok, 16);
    if (!ok || refused < MAGIC_SYNC_APPEND || refused > MAGIC_SYNC_PEER_END) return;
    qWarning() << "Sync: a frame was refused:" << code << Qt::hex << refused;

    if (refused == MAGIC_SYNC_APPEND) onSyncFrame(MAGIC_SYNC_APPEND_RESPONSE, QJsonObject{ { "error", code } });
    else if (refused == MAGIC_SYNC_READ) onSyncFrame(MAGIC_SYNC_READ_RESPONSE, QJsonObject{ { "error", code } });
    else if (refused == MAGIC_SYNC_SET_ENABLED) onSyncFrame(MAGIC_SYNC_SET_ENABLED_RESPONSE, QJsonObject{ { "error", code } });
    else if (refused == MAGIC_SYNC_COMPACT_BEGIN || refused == MAGIC_SYNC_COMPACT_COMMIT) abortFold(code, 60);
    else if (refused == MAGIC_SYNC_PEER_OFFER) onPeerFrame(MAGIC_SYNC_PEER_OFFER_RESPONSE, QJsonObject{ { "error", code } });
}

} // namespace synapsys::controller
