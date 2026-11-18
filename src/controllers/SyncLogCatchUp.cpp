// SyncLogController: catching up from a sibling (17d-2).
//
// A device back after more than ten minutes offers a catch-up to each of
// its siblings in turn, the one seen last first, until one online takes it
// (SYNC_PEER_OFFER; the server pairs the two). Both say their heads in a
// hello sealed under a key from the SK (SyncPeer), then each streams the
// entries the other lacks that it holds (its own and those it read, the
// whole ones where the log has only stubs), ends its stream, and applies
// what came. The log is read meanwhile, and again after. Either
// side may also be a giver for another device's catch-up at the same time.

#include "SyncLogController.h"

#include <QDebug>
#include <QTimer>

#include <algorithm>

#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"

using synapsys::network::AccountKeys;
using synapsys::network::SyncPeer;

namespace synapsys::controller {

void SyncLogController::maybeCatchUp() {
    if (!online() || catchingUp_ || !siblings_) return;

    // The one seen last first: the likeliest to be online and to know the most.
    QList<Sibling> siblings = siblings_();
    siblings.erase(std::remove_if(siblings.begin(), siblings.end(),
                                  [this](const Sibling& s) { return s.deviceId == deviceId_ || !model::ids::isDeviceId(s.deviceId); }),
                   siblings.end());
    std::stable_sort(siblings.begin(), siblings.end(), [](const Sibling& a, const Sibling& b) { return a.lastActiveMs > b.lastActiveMs; });

    candidates_.clear();
    for (const Sibling& s : siblings) candidates_ << s.deviceId;
    catchingUp_ = true;
    caughtUpThisConnection_ = true;
    offerNext();
}

void SyncLogController::offerNext() {
    if (!catchingUp_) return;
    if (candidates_.isEmpty() || !online()) {
        finishCatchUp();
        return;
    }

    // Not paired within the wait (no answer, or an answer and no pairing): the next one.
    offeredTo_ = candidates_.takeFirst();
    if (!socketManager_->sendSyncFrame(MAGIC_SYNC_PEER_OFFER, QJsonObject{ { "toDeviceId", offeredTo_ } })) {
        finishCatchUp();
        return;
    }
    offerTimer_->start();
}

void SyncLogController::finishCatchUp() {
    if (!catchingUp_) return;
    catchingUp_ = false;
    offeredTo_.clear();
    candidates_.clear();
    offerTimer_->stop();

    // The log for whatever no sibling had.
    read();
}

void SyncLogController::onPeerFrame(quint32 magic, const QJsonObject& obj) {
    if (magic == MAGIC_SYNC_PEER_OFFER_RESPONSE) {
        const syncwire::OfferAnswer answer = syncwire::parseOfferAnswer(obj);
        if (!catchingUp_ || (!answer.toDeviceId.isEmpty() && answer.toDeviceId != offeredTo_)) return;

        // Offline, too many pairs, too many offers, refused before its handler: the next one.
        if (!answer.refusal.error.isEmpty()) {
            offerTimer_->stop();
            offerNext();
        }
        return;
    }

    if (magic == MAGIC_SYNC_PEER_PAIRED) {
        const auto paired = syncwire::parsePaired(obj);
        if (!paired) return;

        // Asked by this device only when it asked that one; a giver whenever a sibling asks.
        if (paired->asker && (!catchingUp_ || paired->peerDeviceId != offeredTo_)) {
            socketManager_->sendSyncFrame(MAGIC_SYNC_PEER_END, QJsonObject{ { "pairId", paired->pairId }, { "reason", "NOT_ASKED" } });
            return;
        }
        if (paired->asker) offerTimer_->stop();
        startPeer(*paired);
        return;
    }

    const QString pairId = obj.value("pairId").toString();
    if (magic == MAGIC_SYNC_PEER_END) {
        if (peers_.contains(pairId)) endPeer(pairId, obj.value("reason").toString(), false);
        return;
    }

    // MAGIC_SYNC_PEER_MSG: a payload, an acknowledgement, or the server's refusal.
    const auto message = syncwire::parsePeerMessage(obj);
    if (!message) return;
    const auto it = peers_.find(message->pairId);
    if (it == peers_.end()) return;
    const std::shared_ptr<PeerRun> run = *it;

    if (!message->refusal.error.isEmpty()) {
        endPeer(message->pairId, message->refusal.error, true);
        return;
    }
    if (message->ack > 0) run->inFlight = std::max(0, run->inFlight - message->ack);
    if (message->malformed) {
        endPeer(message->pairId, QStringLiteral("INVALID_FORMAT"), true);
        return;
    }
    if (!message->payload.isEmpty()) {
        // Every payload acknowledged at once: the server holds at most 8 unacknowledged each way.
        socketManager_->sendSyncFrame(MAGIC_SYNC_PEER_MSG, syncwire::peerMessageRequest(message->pairId, QByteArray(), 1));
        peerPayload(*run, message->payload);
    }
    if (peers_.contains(message->pairId)) pumpPeer(*run);
}

void SyncLogController::startPeer(const syncwire::Paired& paired) {
    AccountKeys::Keys k = keys();
    if (!k.isValid()) {
        socketManager_->sendSyncFrame(MAGIC_SYNC_PEER_END, QJsonObject{ { "pairId", paired.pairId }, { "reason", "NO_KEYS" } });
        if (paired.asker) offerNext();
        return;
    }

    // One pair per two devices: an older one with the same device is replaced.
    for (auto it = peers_.begin(); it != peers_.end();) {
        if ((*it)->peerDeviceId == paired.peerDeviceId) it = peers_.erase(it);
        else ++it;
    }

    auto run = std::make_shared<PeerRun>();
    run->pairId = paired.pairId;
    run->peerDeviceId = paired.peerDeviceId;
    run->asker = paired.asker;
    // A copy of its own, so the key file's is wiped in place below.
    run->peer = std::make_unique<SyncPeer>(QByteArray(k.sk.constData(), k.sk.size()), k.version, deviceId_, paired.peerDeviceId,
                                           paired.asker ? SyncPeer::Role::Asker : SyncPeer::Role::Giver, chain_.heads());
    run->quiet.start();
    peers_.insert(paired.pairId, run);
    k.wipe();

    // The asker opens.
    if (run->asker) {
        const QByteArray hello = run->peer->hello();
        if (hello.isEmpty()) {
            endPeer(paired.pairId, QStringLiteral("FAILED"), true);
            return;
        }
        socketManager_->sendSyncFrame(MAGIC_SYNC_PEER_MSG, syncwire::peerMessageRequest(run->pairId, hello, 0));
        ++run->inFlight;
    }
}

void SyncLogController::peerPayload(PeerRun& run, const QByteArray& payload) {
    run.quiet.restart();
    SyncPeer& peer = *run.peer;
    const QString pairId = run.pairId;

    // The first payload is the other side's hello: then each sends what the other lacks.
    if (!run.helloDone) {
        if (!peer.acceptHello(payload)) {
            qWarning() << "Sync: a catch-up hello did not open:" << peer.error();
            endPeer(pairId, QStringLiteral("FAILED"), true);
            return;
        }
        run.helloDone = true;
        if (!run.asker) {
            const QByteArray hello = peer.hello();
            if (hello.isEmpty()) {
                endPeer(pairId, QStringLiteral("FAILED"), true);
                return;
            }
            socketManager_->sendSyncFrame(MAGIC_SYNC_PEER_MSG, syncwire::peerMessageRequest(pairId, hello, 0));
            ++run.inFlight;
        }
        pushLacking(run);
        return;
    }

    const SyncPeer::Status status = peer.consume(payload);
    const QList<SyncPeer::Entry> entries = peer.takeEntries();
    if (!entries.isEmpty()) {
        QList<Opened> opened;
        opened.reserve(entries.size());
        for (const SyncPeer::Entry& e : entries) opened.append(openPeerEntry(e));
        queueSibling(opened);
    }

    if (status == SyncPeer::Status::Failed) {
        qWarning() << "Sync: a catch-up failed:" << peer.error();
        endPeer(pairId, QStringLiteral("FAILED"), true);
        return;
    }
    if (status == SyncPeer::Status::Finished) run.endWhenSent = true;
}

void SyncLogController::pushLacking(PeerRun& run) {
    SyncPeer& peer = *run.peer;

    // By heads: per device the counters the other has not read, those held here, in order.
    const QMap<QString, network::SyncChain::Range> lacking = chain_.aheadOf(peer.peerHeads());
    int pushed = 0;
    for (auto it = lacking.constBegin(); it != lacking.constEnd(); ++it) {
        const auto held = cache_.constFind(it.key());
        if (held == cache_.constEnd()) continue;
        for (auto e = held->lowerBound(it->from); e != held->constEnd() && e.key() <= it->to; ++e) {
            if (!peer.push(e->kind, e->plaintext)) break;
            ++pushed;
        }
    }
    peer.finish();
    if (pushed > 0) qInfo() << "Sync: handing" << pushed << "entries to a sibling";
}

void SyncLogController::pumpPeer(PeerRun& run) {
    SyncPeer& peer = *run.peer;
    while (run.inFlight < syncwire::kPeerWindow && peer.hasPending()) {
        const QByteArray payload = peer.next();
        if (payload.isEmpty()) break;
        if (!socketManager_->sendSyncFrame(MAGIC_SYNC_PEER_MSG, syncwire::peerMessageRequest(run.pairId, payload, 0))) {
            endPeer(run.pairId, QStringLiteral("GONE"), false);
            return;
        }
        ++run.inFlight;
    }

    // Both streams whole and the last payload passed on: done.
    if (run.endWhenSent && !peer.hasPending() && run.inFlight == 0) endPeer(run.pairId, QStringLiteral("DONE"), true);
}

void SyncLogController::endPeer(const QString& pairId, const QString& reason, bool tell) {
    const std::shared_ptr<PeerRun> run = peers_.take(pairId);
    if (!run) return;
    if (tell && online())
        socketManager_->sendSyncFrame(MAGIC_SYNC_PEER_END, QJsonObject{ { "pairId", pairId }, { "reason", reason.left(32) } });
    if (reason != QLatin1String("DONE")) qInfo() << "Sync: a catch-up ended:" << reason;

    // The asker reads the log next, whatever the sibling managed.
    if (run->asker) finishCatchUp();
}

void SyncLogController::endAllPeers(const QString& reason) {
    // Ended here, not finished: nothing reads the log because of it.
    catchingUp_ = false;
    candidates_.clear();
    offeredTo_.clear();
    offerTimer_->stop();
    const QStringList ids = peers_.keys();
    for (const QString& id : ids) endPeer(id, reason, online());
}

} // namespace synapsys::controller
