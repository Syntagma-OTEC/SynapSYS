/**
 * @file KeyLogController.cpp
 * @brief Implementation of KeyLogController.h.
 * @author SashexSRB
 */

#include "KeyLogController.h"

#include "src/controllers/MessageController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/dm/DmConversations.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/network/DmPeerIdentityStore.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/dialogs/KeyLogAlarmDialog.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QThread>

#include <algorithm>
#include <limits>
#include <utility>

using synapsys::network::KeyLogStore;
namespace keylog = synapsys::network::keylog;

namespace synapsys::controller {

namespace {
    /** @brief The most conversations whose last head heard is remembered (in memory only). */
    constexpr int kMaxHeard = 512;

    /** @brief The controller keylog::headAdmission() asks; none before it is made and after it goes. */
    KeyLogController* admitting = nullptr;

    bool admitThunk(const keylog::SignedHead& head, const QByteArray& serverKey) {
        return !admitting || admitting->admitHead(head, serverKey);
    }

    /** @return Whether two heads are of one tree: the same size and root. */
    bool sameTree(const keylog::SignedHead& a, const keylog::SignedHead& b) {
        return keylog::relate(a, b) == keylog::Relation::Same;
    }
}

KeyLogController::KeyLogController(session::ClientSession* session, network::SocketManager* socket, MessageController* messages,
                                   DmMessageController* dmMessages, DmConversationController* conversations,
                                   UsersTreeModel* members, ChatPage* page, QObject* parent)
    : QObject(parent), session_(session), socket_(socket), messages_(messages), dmMessages_(dmMessages),
      conversations_(conversations), members_(members), page_(page) {
    retry_.setSingleShot(true);
    answer_.setSingleShot(true);
    due_.setSingleShot(true);
    gossip_.setSingleShot(true);
    daily_.setInterval(60 * 60 * 1000);

    // Every key and list proven in the log asks here whether its head can be followed.
    admitting = this;
    keylog::headAdmission() = &admitThunk;
}

KeyLogController::~KeyLogController() {
    if (admitting != this) return;
    admitting = nullptr;
    keylog::headAdmission() = nullptr;
}

void KeyLogController::connectSignals() {
    connect(messages_, &MessageController::keyLogHeadSeen, this, &KeyLogController::onHeadSeen);
    connect(messages_, &MessageController::keyLogFrame, this, &KeyLogController::onKeyLogFrame);
    connect(messages_, &MessageController::deviceFrame, this, [this](quint32 magic, const QJsonObject& obj) {
        if (magic == MAGIC_DEVICE_HELLO_RESPONSE && obj.value("status").toString() == QLatin1String("success")) onConnectionNamed();
    });
    connect(dmMessages_, &DmMessageController::logHeadReceived, this, &KeyLogController::onHeard);
    connect(dmMessages_, &DmMessageController::peerHeadReceived, this, &KeyLogController::onPeerHeard);
    connect(messages_, &MessageController::remoteKeyLogAnswer, this, &KeyLogController::onRemoteConsistency);

    // A connection that ends answers nothing asked on it: the check in flight goes first in line again (a head
    // waiting stays in the store, asked again on the next connection), not counted as failed.
    connect(socket_, &network::SocketManager::connectionEnded, this, [this] {
        if (inFlight_ && !inFlight_->unproven) queue_.prepend(*inFlight_);
        inFlight_.reset();
        while (queue_.size() > kMaxQueue) queue_.removeLast();
        retry_.stop();
        answer_.stop();
        due_.stop();
        headAsked_ = false;
        rechecked_ = false;
        dueMade_ = false;
        remoteAsks_.clear();
    });
    connect(&retry_, &QTimer::timeout, this, [this] {
        if (!headAsked_ && ready()) onConnectionNamed();
        pump();
    });
    connect(&due_, &QTimer::timeout, this, &KeyLogController::pump);

    // No answer in time: as good as an error, asked again later.
    connect(&answer_, &QTimer::timeout, this, [this] {
        if (!inFlight_) return;
        qWarning() << "KeyLog: a consistency check was not answered in time";
        const Ask ask = *inFlight_;
        inFlight_.reset();
        failed(ask);
        pump();
    });
    connect(&gossip_, &QTimer::timeout, this, &KeyLogController::gossipPass);

    // Every hour: a day may have passed for some conversations, and for a head waiting for its proof.
    connect(&daily_, &QTimer::timeout, this, [this] {
        gossipPass();
        refresh();
    });
    daily_.start();

    // The alarm over the open conversation: when it changes, and when the contradictions do.
    auto later = [this] { QMetaObject::invokeMethod(this, &KeyLogController::refresh, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        reset();
        refresh();
    });
    connect(&KeyLogStore::instance(), &KeyLogStore::contradictionsChanged, this, later);
    connect(&KeyLogStore::instance(), &KeyLogStore::unprovenChanged, this, later);

    // A conversation verified (its row changes): it may be due a head.
    // Just verified: told at once (17g-2b); rows as they come only noted.
    connect(conversations_->model(), &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex& from, const QModelIndex& to, const QList<int>& roles) {
                if (!roles.contains(DmConversationsModel::VerifiedRole)) return;
                gossipSoon();
                for (int row = from.row(); row <= to.row(); ++row) {
                    const QModelIndex i = from.sibling(row, 0);
                    noteVerified(i.data(DmConversationsModel::PeerUserIdRole).toString(), i.data(DmConversationsModel::VerifiedRole).toBool());
                }
            });
    connect(conversations_->model(), &QAbstractItemModel::rowsInserted, this, [this](const QModelIndex& parent, int first, int last) {
        for (int row = first; row <= last; ++row) {
            const QModelIndex i = conversations_->model()->index(row, 0, parent);
            const QString peer = i.data(DmConversationsModel::PeerUserIdRole).toString();
            if (!peer.isEmpty() && !verifiedSeen_.contains(peer)) verifiedSeen_.insert(peer, i.data(DmConversationsModel::VerifiedRole).toBool());
        }
    });

    if (page_) connect(page_, &ChatPage::keyLogAlarmDetailsClicked, this, &KeyLogController::showDetails);
}

void KeyLogController::reset() {
    verifiedSeen_.clear();
    replied_.clear();
    pending_.clear();
    queue_.clear();
    inFlight_.reset();
    retry_.stop();
    answer_.stop();
    due_.stop();
    gossip_.stop();
    heard_.clear();
    headAsked_ = false;
    rechecked_ = false;
    dueMade_ = false;
    fullWarned_ = false;
}

bool KeyLogController::ready() const {
    return session_->isAuthenticated() && !session_->dmAccountId().isEmpty() && !session_->dmMasterKey().isEmpty()
        && KeyLogStore::instance().isOpen() && !serverKey().isEmpty();
}

QByteArray KeyLogController::serverKey() const {
    const QByteArray key = socket_->currentServerIdentityKey();
    return key.size() == int(crypto_sign_PUBLICKEYBYTES) ? key : QByteArray();
}

QByteArray KeyLogController::linkedKeyOfOpen() const {
    const QString peer = session_->currentDmPeerId();
    if (!network::peer::isRemote(peer)) return {};
    const QByteArray key = socket_->serverKeyOf(peer);
    return key.size() == int(crypto_sign_PUBLICKEYBYTES) ? key : QByteArray();
}

QString KeyLogController::serverLabel(const QByteArray& key) const {
    // Its alias here, or, for one no longer linked, the start of its fingerprint.
    const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOfServerKey(key));
    if (server && !server->alias.isEmpty()) return server->alias;
    const QString fp = network::peer::fingerprintOf(key);
    return fp.left(4) + QLatin1Char(' ') + fp.mid(4, 4) + QStringLiteral(" …");
}

QString KeyLogController::shownName(const QString& userId) const {
    // Someone on a linked server: "name@alias" as their server last told it (17g-2).
    if (network::peer::isRemote(userId)) return network::PlexusPeersStore::instance().shownName(userId);
    const QString shown = members_ ? members_->shownNameOf(userId.toULongLong()) : QString();
    return shown.isEmpty() ? userId : shown;
}

// --- Heads ----------------------------------------------------------------------------------

void KeyLogController::storeOpened() {
    // Heads that came before the store could hold them, compared now (keys were taken under them: kept past the
    // cap if need be); then the alarm as it stands.
    const auto waiting = std::exchange(pending_, {});
    for (const auto& [head, via] : waiting) {
        const QByteArray key = serverKey();
        const std::optional<keylog::SignedHead> held = KeyLogStore::instance().head(key);
        if (held && via.isEmpty() && keylog::relate(*held, head) == keylog::Relation::NeedProof)
            KeyLogStore::instance().addUnproven(key, head, QDateTime::currentMSecsSinceEpoch(), true);
        observe(head, via);
    }
    refresh();

    // Named already on this connection (the store opens as the HELLO's answer is read): asked from here.
    onConnectionNamed();
}

void KeyLogController::onHeadSeen(const QJsonObject& sth) {
    // Only a head the pinned key signed counts; anything else proves nothing either way.
    const QByteArray key = serverKey();
    const std::optional<keylog::SignedHead> head = keylog::SignedHead::fromJson(sth);
    if (!head || !head->verify(key)) return;
    observe(*head);
}

void KeyLogController::observe(const keylog::SignedHead& head, const QString& viaUserId) {
    if (!head.isValid()) return;

    // Before the store is open (the DM identity not known yet): kept a moment, compared once it is.
    if (!KeyLogStore::instance().isOpen()) {
        const bool known = std::any_of(pending_.cbegin(), pending_.cend(), [&](const auto& p) { return sameTree(p.first, head); });
        if (!known && pending_.size() < kMaxPending) pending_.append({ head, viaUserId });
        return;
    }
    const QByteArray key = serverKey();
    if (key.isEmpty()) return;

    KeyLogStore& store = KeyLogStore::instance();
    const std::optional<keylog::SignedHead> held = store.head(key);
    if (!held) {
        store.setHead(key, head);
        gossipSoon();
        return;
    }

    switch (keylog::relate(*held, head)) {
        case keylog::Relation::Same:
            return;
        case keylog::Relation::Fork:
            contradict(*held, head, KeyLogStore::Reason::Fork, {}, viaUserId);
            return;
        case keylog::Relation::NeedProof:
            break;
    }

    // A head waiting for its proof of the same size: the same tree is checked already; another root is two logs.
    for (const KeyLogStore::Unproven& u : store.unproven(key)) {
        switch (keylog::relate(u.head, head)) {
            case keylog::Relation::Same:
                return;
            case keylog::Relation::Fork:
                contradict(u.head, head, KeyLogStore::Reason::Fork, {}, viaUserId);
                return;
            case keylog::Relation::NeedProof:
                break;
        }
    }

    // The server's own (a key or a list may have been taken under it): kept, sealed, until proven. One heard in a
    // conversation vouched for nothing here: asked about once, in memory.
    if (!viaUserId.isEmpty()) {
        enqueue(Ask{ *held, head, viaUserId, QString() });
        return;
    }
    if (!store.addUnproven(key, head, QDateTime::currentMSecsSinceEpoch())) {
        if (!fullWarned_) qWarning() << "KeyLog: too many heads wait for their proof; keys and lists under new ones are refused";
        fullWarned_ = true;
        return;
    }
    pump();
}

bool KeyLogController::admitHead(const keylog::SignedHead& head, const QByteArray& serverKey) {
    // Proofs are checked where keys are taken, on this thread; anything else is not followed, so not taken.
    if (QThread::currentThread() != thread()) {
        qWarning() << "KeyLog: a key proven off the main thread; refused";
        return false;
    }

    if (serverKey.isEmpty()) return true;

    // A linked server's (17g-2): taken only under the head takeRemote() just checked and holds for it.
    if (serverKey != this->serverKey()) {
        if (!KeyLogStore::instance().isOpen()) return false;
        const QList<keylog::SignedHead> held = KeyLogStore::instance().remoteHeads(serverKey);
        return std::any_of(held.cbegin(), held.cend(), [&](const keylog::SignedHead& h) { return keylog::relate(h, head) == keylog::Relation::Same; });
    }

    // Before the store opens: kept in memory until it does, as many as kMaxPending.
    if (!KeyLogStore::instance().isOpen()) {
        observe(head);
        return std::any_of(pending_.cbegin(), pending_.cend(), [&](const auto& p) { return sameTree(p.first, head); });
    }

    observe(head);

    // Taken when it is held, waits for its proof, or is a fork already raised; not when it could not be kept.
    KeyLogStore& store = KeyLogStore::instance();
    const std::optional<keylog::SignedHead> held = store.head(serverKey);
    if (!held) return false;
    if (keylog::relate(*held, head) != keylog::Relation::NeedProof) return true;
    for (const KeyLogStore::Unproven& u : store.unproven(serverKey))
        if (u.head.size == head.size) return true;
    return false;
}

bool KeyLogController::takeRemote(const QByteArray& serverKey, const QJsonObject& answer) {
    KeyLogStore& store = KeyLogStore::instance();
    if (!store.isOpen() || serverKey.size() != int(crypto_sign_PUBLICKEYBYTES) || serverKey == this->serverKey()) return false;

    const keylog::RemoteCheck check = keylog::checkRemote(serverKey, answer, store.remoteHeads(serverKey));
    switch (check.result) {
        case keylog::RemoteCheck::Result::Ok:
            store.setRemoteHead(serverKey, check.head);
            return true;

        case keylog::RemoteCheck::Result::Fork:
        case keylog::RemoteCheck::Result::BadProof: {
            // Two signed heads that cannot both be one log: kept as evidence, like the home server's.
            KeyLogStore::Contradiction c;
            c.serverKey = serverKey;
            c.held = check.against;
            c.other = check.head;
            c.reason = check.result == keylog::RemoteCheck::Result::Fork ? KeyLogStore::Reason::Fork : KeyLogStore::Reason::Proof;
            c.proof = check.proof;
            c.foundMs = QDateTime::currentMSecsSinceEpoch();
            if (store.addContradiction(c))
                qWarning() << "KeyLog: a linked server's log contradicts" << (check.viaWitness ? "this server's view of it" : "the head held");
            return false;
        }

        case keylog::RemoteCheck::Result::Refused:
            return false;
    }
    return false;
}

void KeyLogController::onHeard(const QString& peerUserId, const QString& payload) {
    // A linked server's person tells of their own server's log, not this one's (17g-2b).
    if (!ready() || peerUserId.isEmpty() || network::peer::isRemote(peerUserId)) return;

    // Two heads a minute per conversation at most (the head held, one not proven yet): a peer cannot keep the
    // server busy with old ones.
    if (!mayHear(peerUserId)) return;

    // Verified conversations only; never one's own devices; the server's own signature, under the key pinned here.
    const QString own = QString::number(session_->user().userId());
    const bool verified = network::DmPeerIdentityStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).verified;
    const std::optional<keylog::SignedHead> heard = keylog::parseGossipPayload(payload);
    const QByteArray key = serverKey();
    const bool signedByServer = heard && heard->verify(key);
    const std::optional<keylog::SignedHead> held = KeyLogStore::instance().head(key);

    const keylog::Heard decision = keylog::onHeard(verified, peerUserId == own, heard, signedByServer, held);
    if (decision != keylog::Heard::Ignore) replyOnce(peerUserId);
    switch (decision) {
        case keylog::Heard::Ignore:
        case keylog::Heard::Agree:
            return;
        case keylog::Heard::Keep:
            KeyLogStore::instance().setHead(key, *heard);
            gossipSoon();
            return;
        case keylog::Heard::Fork:
            contradict(*held, *heard, KeyLogStore::Reason::Fork, {}, peerUserId);
            return;
        case keylog::Heard::AskProof:
            observe(*heard, peerUserId);
            return;
    }
}

void KeyLogController::noteVerified(const QString& peerUserId, bool verified) {
    if (peerUserId.isEmpty()) return;
    const auto it = verifiedSeen_.constFind(peerUserId);
    const std::optional<bool> was = it == verifiedSeen_.constEnd() ? std::nullopt : std::optional<bool>(*it);
    verifiedSeen_.insert(peerUserId, verified);

    // A new verification: a head heard from now on may be answered once again; this side tells at once.
    if (!verified || keylog::tellOnVerified(was, verified)) replied_.remove(peerUserId);
    if (keylog::tellOnVerified(was, verified)) tellNow(peerUserId);
}

void KeyLogController::replyOnce(const QString& peerUserId) {
    const bool verified = network::DmPeerIdentityStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).verified;
    if (!keylog::replyWithHeads(verified, true, replied_.contains(peerUserId))) return;
    replied_.insert(peerUserId);
    tellNow(peerUserId);
}

void KeyLogController::tellNow(const QString& peerUserId) {
    if (!ready() || !session_->isDmDeviceLinked() || !socket_->isConnected()) return;
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    if (peerUserId == own || network::peer::isUnanswered(peerUserId) || !dmconv::exists(account, peerUserId, own)) return;

    KeyLogStore& store = KeyLogStore::instance();
    const std::optional<keylog::SignedHead> head = store.head(serverKey());
    if (!head) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // A linked server's person: their server's head as held here (if one is), and this server's own.
    if (network::peer::isRemote(peerUserId)) {
        const QByteArray theirKey = socket_->serverKeyOf(peerUserId);
        const std::optional<keylog::SignedHead> theirs = theirKey.isEmpty() ? std::nullopt : store.remoteHead(theirKey);
        if (theirs) dmMessages_->sendPeerHead(peerUserId, keylog::peerHeadPayload(network::peer::fingerprintOf(theirKey), *theirs));
        if (dmMessages_->sendPeerHead(peerUserId, keylog::peerHeadPayload(network::peer::fingerprintOf(serverKey()), *head)) && theirs)
            store.noteGossip({ peerUserId }, *theirs, now, head);
        return;
    }
    if (dmMessages_->sendLogHead(peerUserId, keylog::gossipPayload(*head))) store.noteGossip({ peerUserId }, *head, now);
}

bool KeyLogController::mayHear(const QString& peerUserId) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto last = heard_.constFind(peerUserId);
    const bool within = last != heard_.constEnd() && now - last->first >= 0 && now - last->first < kHeardIntervalMs;
    if (within && last->second >= kHeardPerInterval) return false;
    if (!within && heard_.size() >= kMaxHeard) heard_.clear();
    heard_.insert(peerUserId, within ? qMakePair(last->first, last->second + 1) : qMakePair(now, 1));
    return true;
}

// --- Peer heads (17g-2b) ----------------------------------------------------------------------

void KeyLogController::onPeerHeard(const QString& peerUserId, const QString& payload) {
    // Only a linked server's person tells of servers by name; never about an address nobody was found at.
    if (!ready() || !network::peer::isRemote(peerUserId) || network::peer::isUnanswered(peerUserId)) return;
    if (!mayHear(peerUserId)) return;

    KeyLogStore& store = KeyLogStore::instance();
    const bool verified = network::DmPeerIdentityStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).verified;
    const std::optional<keylog::PeerHead> heard = keylog::parsePeerHeadPayload(payload);

    // Which server it names: this one, or a linked one whose key is held here.
    const QByteArray home = serverKey();
    const bool isHome = heard && !home.isEmpty() && heard->fingerprint == network::peer::fingerprintOf(home);
    const auto linked = heard && !isHome ? network::PlexusPeersStore::instance().byFingerprint(heard->fingerprint) : std::nullopt;
    const QByteArray key = isHome ? home : linked ? linked->key : QByteArray();
    const bool known = !isHome && !key.isEmpty() && key != home;
    const bool signedByIt = heard && !key.isEmpty() && heard->head.verify(key);
    const std::optional<keylog::SignedHead> held = isHome ? store.head(key) : known ? store.remoteHead(key) : std::nullopt;

    const keylog::PeerHeard decision = keylog::onPeerHeard(verified, true, heard, isHome, known, signedByIt, held);
    if (decision != keylog::PeerHeard::Ignore) replyOnce(peerUserId);
    switch (decision) {
        case keylog::PeerHeard::Ignore:
        case keylog::PeerHeard::Agree:
            return;

        // This server's own head, as they hold it: the log-head decision, as from a conversation here.
        case keylog::PeerHeard::Home:
            switch (keylog::onHeard(verified, false, heard->head, signedByIt, held)) {
                case keylog::Heard::Ignore:
                case keylog::Heard::Agree:
                    return;
                case keylog::Heard::Keep:
                    store.setHead(key, heard->head);
                    gossipSoon();
                    return;
                case keylog::Heard::Fork:
                    contradict(*held, heard->head, KeyLogStore::Reason::Fork, {}, peerUserId);
                    return;
                case keylog::Heard::AskProof:
                    observe(heard->head, peerUserId);
                    return;
            }
            return;

        case keylog::PeerHeard::Fork:
            contradictRemote(key, *held, heard->head, KeyLogStore::Reason::Fork, {}, peerUserId);
            return;

        // Another size: that server proves the two consistent, asked through this one (its own cons-q).
        case keylog::PeerHeard::AskProof: {
            const keylog::SignedHead& older = held->size < heard->head.size ? *held : heard->head;
            const keylog::SignedHead& newer = held->size < heard->head.size ? heard->head : *held;
            const QString id = heard->fingerprint + QLatin1Char('/') + QString::number(older.size) + QLatin1Char('/') + QString::number(newer.size);
            // Asks left unanswered for a minute are dropped: the same two heads may be asked again.
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            for (auto it = remoteAsks_.begin(); it != remoteAsks_.end();)
                it = now - it->askedMs >= kRemoteAskTimeoutMs || now < it->askedMs ? remoteAsks_.erase(it) : std::next(it);
            if (remoteAsks_.contains(id)) return;
            if (remoteAsks_.size() >= kMaxRemoteAsks) remoteAsks_.erase(remoteAsks_.begin());
            const QJsonObject body{ { "server", heard->fingerprint },
                                    { "from", static_cast<double>(older.size) },
                                    { "to", static_cast<double>(newer.size) } };
            if (socket_->sendKeyLogFrame(MAGIC_KEYLOG_CONSISTENCY, body))
                remoteAsks_.insert(id, RemoteAsk{ key, *held, heard->head, peerUserId, now });
            return;
        }
    }
}

void KeyLogController::onRemoteConsistency(const QByteArray& serverKey, const QJsonObject& answer) {
    if (!ready() || serverKey.isEmpty() || serverKey == this->serverKey()) return;

    // Only an answer to a question asked: by its server and both sizes.
    const QString fingerprint = network::peer::fingerprintOf(serverKey);
    const QString id = fingerprint + QLatin1Char('/') + QString::number(static_cast<qint64>(answer.value("from").toDouble()))
                     + QLatin1Char('/') + QString::number(static_cast<qint64>(answer.value("to").toDouble()));
    const auto it = remoteAsks_.find(id);
    if (it == remoteAsks_.end() || it->serverKey != serverKey) return;
    const RemoteAsk ask = *it;
    remoteAsks_.erase(it);

    const keylog::SignedHead& older = ask.held.size < ask.heard.size ? ask.held : ask.heard;
    const keylog::SignedHead& newer = ask.held.size < ask.heard.size ? ask.heard : ask.held;
    const QString error = answer.value("error").toString();

    // Beyond its log by its own word: a head it signed that it cannot place. Other errors prove nothing.
    if (!error.isEmpty()) {
        if (error == QLatin1String("OUT_OF_RANGE"))
            contradictRemote(serverKey, ask.held, ask.heard, KeyLogStore::Reason::Range, {}, ask.viaUserId);
        return;
    }
    if (keylog::consistent(older, newer, answer.value("proof"))) {
        // Proven: a larger head heard is now this device's view of that server too.
        if (newer.size == ask.heard.size && newer.root == ask.heard.root) KeyLogStore::instance().setRemoteHead(serverKey, ask.heard);
        return;
    }
    contradictRemote(serverKey, ask.held, ask.heard, KeyLogStore::Reason::Proof,
                     keylog::proofHashes(answer.value("proof")).value_or(QList<QByteArray>()), ask.viaUserId);
}

void KeyLogController::contradictRemote(const QByteArray& serverKey, const keylog::SignedHead& held, const keylog::SignedHead& other,
                                        KeyLogStore::Reason reason, const QList<QByteArray>& proof, const QString& viaUserId) {
    KeyLogStore::Contradiction c;
    c.serverKey = serverKey;
    c.held = held;
    c.other = other;
    c.reason = reason;
    c.proof = proof;
    c.viaUserId = viaUserId;
    c.foundMs = QDateTime::currentMSecsSinceEpoch();
    if (!KeyLogStore::instance().addContradiction(c)) return;

    qWarning() << "KeyLog: a linked server's log contradicts what a conversation was told; its alarm is raised";
    emit contradictionFound(keylog::contradictionId(held, other));
    refresh();
}

// --- Consistency ------------------------------------------------------------------------------

void KeyLogController::onConnectionNamed() {
    if (!ready()) return;

    // The server's latest head once a connection, so a log that grew is checked even with nothing fetched.
    if (!headAsked_ && !retry_.isActive()) headAsked_ = socket_->sendKeyLogFrame(MAGIC_KEYLOG_HEAD, QJsonObject());

    // Every head waiting for its proof asked again on a new connection (and at the start), whatever its wait.
    if (!dueMade_) {
        dueMade_ = true;
        KeyLogStore::instance().makeDue();
    }
    recheckStanding();
    pump();
    gossipSoon();
}

void KeyLogController::recheckStanding() {
    if (rechecked_) return;
    rechecked_ = true;

    // A refused proof or a head beyond the log may have been the server's mistake: asked again once a
    // connection; a valid proof between the same two heads clears it. Two roots for one size never clear.
    for (const KeyLogStore::Contradiction& c : KeyLogStore::instance().standing(serverKey())) {
        if (c.reason == KeyLogStore::Reason::Fork || c.held.size == c.other.size) continue;
        enqueue(Ask{ c.held, c.other, c.viaUserId, c.id });
    }
}

void KeyLogController::enqueue(const Ask& ask) {
    if (ask.held.size == ask.other.size) return;

    // Once: the same two heads asked or waiting are not asked again.
    auto same = [&ask](const Ask& a) {
        return a.older() == ask.older() && a.newer() == ask.newer() && a.recheck == ask.recheck;
    };
    if (inFlight_ && same(*inFlight_)) return;
    if (std::any_of(queue_.cbegin(), queue_.cend(), same)) return;

    queue_.append(ask);
    while (queue_.size() > kMaxQueue) queue_.removeFirst();
    pump();
}

void KeyLogController::tidyUnproven() {
    KeyLogStore& store = KeyLogStore::instance();
    const QByteArray key = serverKey();
    const std::optional<keylog::SignedHead> held = store.head(key);
    if (!held) return;

    // One equal to the head held waits no more; one of its size with another root is two logs.
    for (const KeyLogStore::Unproven& u : store.unproven(key)) {
        switch (keylog::relate(*held, u.head)) {
            case keylog::Relation::Same:
                store.settle(u.head);
                break;
            case keylog::Relation::Fork:
                contradict(*held, u.head, KeyLogStore::Reason::Fork, {}, QString());
                store.settle(u.head);
                break;
            case keylog::Relation::NeedProof:
                break;
        }
    }
}

void KeyLogController::pump() {
    if (inFlight_ || retry_.isActive() || !ready() || !socket_->isConnected()) return;

    // Heads heard and contradictions asked about again first, in order; then the heads waiting in the store,
    // the one due longest first, each against the head held now.
    std::optional<Ask> next;
    if (!queue_.isEmpty()) {
        next = queue_.first();
    } else {
        tidyUnproven();
        KeyLogStore& store = KeyLogStore::instance();
        const QByteArray key = serverKey();
        const std::optional<keylog::SignedHead> held = store.head(key);
        if (!held) return;

        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        std::optional<KeyLogStore::Unproven> pick;
        qint64 soonest = std::numeric_limits<qint64>::max();
        for (const KeyLogStore::Unproven& u : store.unproven(key)) {
            if (u.nextMs > now) {
                soonest = std::min(soonest, u.nextMs);
                continue;
            }
            if (!pick || u.nextMs < pick->nextMs) pick = u;
        }

        // None due: the next one wakes this up.
        if (!pick) {
            if (soonest != std::numeric_limits<qint64>::max())
                due_.start(static_cast<int>(std::clamp<qint64>(soonest - now, 1000, keylog::kRetryLongestMs)));
            return;
        }
        next = Ask{ *held, pick->head, QString(), QString(), true };
    }

    const QJsonObject ask{ { "from", static_cast<double>(next->older().size) }, { "to", static_cast<double>(next->newer().size) } };
    if (!socket_->sendKeyLogFrame(MAGIC_KEYLOG_CONSISTENCY, ask)) return;
    if (!next->unproven) queue_.removeFirst();
    inFlight_ = next;
    answer_.start(keylog::kAnswerTimeoutMs);
}

void KeyLogController::onKeyLogFrame(quint32 magic, const QJsonObject& obj) {
    const QString error = obj.value("error").toString();
    const bool limited = error == QLatin1String("RATE_LIMITED");
    const int waitMs = static_cast<int>(std::clamp<qint64>(obj.value("retryAfterSeconds").toInt(1) * 1000LL, 1000,
                                                           keylog::kRateLimitLongestMs));

    if (magic == MAGIC_KEYLOG_HEAD_RESPONSE) {
        if (obj.value("status").toString() == QLatin1String("success")) {
            onHeadSeen(obj.value("sth").toObject());
        } else if (limited) {
            // Asked again once the wait is over.
            headAsked_ = false;
            retry_.start(waitMs);
        }
        return;
    }

    if (magic != MAGIC_KEYLOG_CONSISTENCY_RESPONSE || !inFlight_) return;

    // An answer to other sizes than asked is not this one's (one that came after its time ran out): the check
    // asked stays in flight.
    const auto from = keylog::detail::integerOf(obj.value("from"));
    const auto to = keylog::detail::integerOf(obj.value("to"));
    if ((from && *from != inFlight_->older().size) || (to && *to != inFlight_->newer().size)) {
        qWarning() << "KeyLog: a consistency answer for other sizes than asked; ignored";
        return;
    }
    answer_.stop();
    const Ask ask = *inFlight_;
    inFlight_.reset();

    // Waited out, then asked again, before anything else; not a failure.
    if (limited) {
        if (!ask.unproven) queue_.prepend(ask);
        retry_.start(waitMs);
        return;
    }

    if (obj.value("status").toString() == QLatin1String("success")) {
        if (keylog::consistent(ask.older(), ask.newer(), obj.value("proof"))) {
            proven(ask);
        } else {
            // The proof as sent, as far as it is shaped like one: evidence, not something to trust.
            QList<QByteArray> proof;
            for (const QJsonValue& v : obj.value("proof").toArray()) {
                if (proof.size() >= keylog::kMaxProofHashes) break;
                const QByteArray hash = keylog::detail::base64Of(v);
                if (hash.size() == keylog::kHashBytes) proof << hash;
            }
            contradict(ask.held, ask.other, KeyLogStore::Reason::Proof, proof, ask.viaUserId);
            if (ask.unproven) KeyLogStore::instance().settle(ask.other);
        }
    } else if (error == QLatin1String("OUT_OF_RANGE")) {
        // The server says its log is smaller than a head it signed: that head is of another log.
        contradict(ask.held, ask.other, KeyLogStore::Reason::Range, {}, ask.viaUserId);
        if (ask.unproven) KeyLogStore::instance().settle(ask.other);
    } else {
        // SERVER_ERROR, INVALID_FORMAT, anything else: nothing proven either way; asked again later.
        qWarning() << "KeyLog: a consistency check was not answered:" << error;
        failed(ask);
    }
    pump();
}

void KeyLogController::failed(const Ask& ask) {
    // A head waiting is asked again after the backoff; one heard, or a contradiction asked about again, waits for
    // the next time it is heard (or the next connection).
    if (ask.unproven) KeyLogStore::instance().noteFailure(ask.other, QDateTime::currentMSecsSinceEpoch());
    refresh();
}

void KeyLogController::proven(const Ask& ask) {
    KeyLogStore& store = KeyLogStore::instance();
    if (!ask.recheck.isEmpty()) store.resolve(ask.recheck);

    const QByteArray key = serverKey();
    const std::optional<keylog::SignedHead> held = store.head(key);

    // A head waiting, proven against the head held when asked: settled, and held instead if larger. Held another
    // meanwhile: it waits, asked again against that one.
    if (ask.unproven) {
        if (!held || !sameTree(*held, ask.held)) return;
        if (ask.other.size > held->size) {
            store.setHead(key, ask.other);
            gossipSoon();
        }
        store.settle(ask.other);
        tidyUnproven();
        return;
    }

    // The larger head grows out of the one held: held instead. Held another meanwhile, compared with that.
    if (!held || ask.newer().size <= held->size) return;
    if (keylog::relate(*held, ask.older()) == keylog::Relation::Same) {
        store.setHead(key, ask.newer());
        gossipSoon();
        return;
    }
    observe(ask.newer(), ask.viaUserId);
}

void KeyLogController::contradict(const keylog::SignedHead& held, const keylog::SignedHead& other, KeyLogStore::Reason reason,
                                  const QList<QByteArray>& proof, const QString& viaUserId) {
    KeyLogStore::Contradiction c;
    c.serverKey = serverKey();
    c.held = held;
    c.other = other;
    c.reason = reason;
    c.proof = proof;
    c.viaUserId = viaUserId;
    c.foundMs = QDateTime::currentMSecsSinceEpoch();
    if (c.serverKey.isEmpty() || !KeyLogStore::instance().addContradiction(c)) return;

    qWarning() << "KeyLog: the server's key log contradicts itself; the alarm is raised";
    emit contradictionFound(keylog::contradictionId(held, other));
    refresh();
}

// --- Gossip -----------------------------------------------------------------------------------

void KeyLogController::gossipSoon(int delayMs) {
    if (!gossip_.isActive() || gossip_.remainingTime() > delayMs) gossip_.start(delayMs);
}

void KeyLogController::gossipPass() {
    if (!ready() || !session_->isDmDeviceLinked() || !socket_->isConnected()) return;

    KeyLogStore& store = KeyLogStore::instance();
    const std::optional<keylog::SignedHead> head = store.head(serverKey());
    if (!head) return;

    // Each verified conversation there is, when its last head told is not this one and a day has passed.
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString payload = keylog::gossipPayload(*head);

    // Besides it, the newest head still waiting for its proof: a peer holding a larger one asks for the proof too.
    std::optional<keylog::SignedHead> extra;
    for (const KeyLogStore::Unproven& u : store.unproven(serverKey()))
        if (!extra || u.head.size > extra->size) extra = u.head;
    const QString extraPayload = extra ? keylog::gossipPayload(*extra) : QString();

    QStringList peers = network::DmPeerIdentityStore::verifiedPeers(account, session_->dmMasterKey()).values();
    peers.sort();

    QStringList told;
    for (const QString& peer : peers) {
        // A linked server's person: their server's head as this device holds it, and this server's own, each
        // named by its server ("peer-head:", 17g-2b), on the same once-a-day rule.
        if (network::peer::isRemote(peer)) {
            if (network::peer::isUnanswered(peer) || !dmconv::exists(account, peer, own)) continue;
            const QByteArray theirKey = socket_->serverKeyOf(peer);
            const std::optional<keylog::SignedHead> theirs = theirKey.isEmpty() ? std::nullopt : store.remoteHead(theirKey);
            if (!theirs || !keylog::gossipDue(*theirs, store.gossipSent(peer), now, head)) continue;
            if (told.size() >= kMaxGossipPerPass) {
                gossipSoon(60 * 1000);
                break;
            }
            if (!dmMessages_->sendPeerHead(peer, keylog::peerHeadPayload(network::peer::fingerprintOf(theirKey), *theirs))) continue;
            dmMessages_->sendPeerHead(peer, keylog::peerHeadPayload(network::peer::fingerprintOf(serverKey()), *head));
            told << peer;
            store.noteGossip({ peer }, *theirs, now, head);
            continue;
        }

        if (peer == own || !dmconv::exists(account, peer, own)) continue;
        if (!keylog::gossipDue(*head, store.gossipSent(peer), now, extra)) continue;

        // A few at a time: the rest a minute later.
        if (told.size() >= kMaxGossipPerPass) {
            gossipSoon(60 * 1000);
            break;
        }
        if (!dmMessages_->sendLogHead(peer, payload)) continue;
        told << peer;
        if (!extraPayload.isEmpty()) dmMessages_->sendLogHead(peer, extraPayload);
    }
    QStringList here;
    for (const QString& peer : std::as_const(told))
        if (!network::peer::isRemote(peer)) here << peer;
    store.noteGossip(here, *head, now, extra);
}

// --- The alarm --------------------------------------------------------------------------------

bool KeyLogController::alarmStanding() const {
    return KeyLogStore::instance().isOpen() && !KeyLogStore::instance().standing(serverKey()).isEmpty();
}

bool KeyLogController::cannotVerify() const {
    if (!KeyLogStore::instance().isOpen()) return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QList<KeyLogStore::Unproven> waiting = KeyLogStore::instance().unproven(serverKey());
    return std::any_of(waiting.cbegin(), waiting.cend(),
                       [now](const KeyLogStore::Unproven& u) { return keylog::cannotVerify(u.firstMs, u.failures, now); });
}

void KeyLogController::refresh() {
    const QList<KeyLogStore::Contradiction> standing =
        KeyLogStore::instance().isOpen() ? KeyLogStore::instance().standing(serverKey()) : QList<KeyLogStore::Contradiction>();
    const bool now = !standing.isEmpty();
    if (now != standing_) {
        standing_ = now;
        emit alarmChanged(now);
    }
    if (!page_) return;

    // Over every conversation with this server's people while one stands, named after the newest one's; else the
    // amber notice while a head has waited too long for its proof.
    const bool open = session_->isAuthenticated() && !session_->currentDmPeerId().isEmpty();

    // A conversation with a linked server's person (17g-2): that server's own contradictions, named after it.
    const QByteArray linked = open ? linkedKeyOfOpen() : QByteArray();
    if (!linked.isEmpty() && KeyLogStore::instance().isOpen()) {
        const QList<KeyLogStore::Contradiction> theirs = KeyLogStore::instance().standing(linked);
        if (!theirs.isEmpty()) {
            const QString via = theirs.last().viaUserId;
            page_->setKeyLogBanner(ChatPage::KeyLogBanner::Alarm, via.isEmpty() ? QString() : shownName(via), serverLabel(linked));
            return;
        }
    }
    if (now) {
        const QString via = standing.last().viaUserId;
        page_->setKeyLogBanner(open ? ChatPage::KeyLogBanner::Alarm : ChatPage::KeyLogBanner::Hidden,
                               via.isEmpty() ? QString() : shownName(via));
        return;
    }
    page_->setKeyLogBanner(open && cannotVerify() ? ChatPage::KeyLogBanner::CannotVerify : ChatPage::KeyLogBanner::Hidden);
}

void KeyLogController::showDetails() {
    if (!page_) return;
    KeyLogStore& store = KeyLogStore::instance();
    const QByteArray key = serverKey();
    const QList<KeyLogStore::Contradiction> standing = store.standing(key);
    ui::OverlayOptions options;
    options.heading = false;

    // Over a linked server's person's conversation, its server's contradiction (17g-2): which server, by alias
    // and fingerprint, both heads, Mark as resolved.
    const QByteArray linked = linkedKeyOfOpen();
    const QList<KeyLogStore::Contradiction> theirs = linked.isEmpty() ? QList<KeyLogStore::Contradiction>() : store.standing(linked);
    if (!theirs.isEmpty()) {
        const KeyLogStore::Contradiction& newest = theirs.last();
        const QString fp = network::peer::fingerprintOf(linked);
        QStringList groups;
        for (int i = 0; i < fp.size(); i += 4) groups << fp.mid(i, 4);
        auto* dialog = new KeyLogAlarmDialog(newest, newest.viaUserId.isEmpty() ? QString() : shownName(newest.viaUserId),
                                             static_cast<int>(theirs.size()) - 1, serverLabel(linked), groups.join(QLatin1Char(' ')));
        connect(dialog, &KeyLogAlarmDialog::resolveConfirmed, this, &KeyLogController::resolveByUser);
        ui::Overlay::open(dialog, page_->window(), options);
        return;
    }

    if (!standing.isEmpty()) {
        const KeyLogStore::Contradiction& newest = standing.last();
        auto* dialog = new KeyLogAlarmDialog(newest, newest.viaUserId.isEmpty() ? QString() : shownName(newest.viaUserId),
                                             static_cast<int>(standing.size()) - 1);
        connect(dialog, &KeyLogAlarmDialog::resolveConfirmed, this, &KeyLogController::resolveByUser);
        ui::Overlay::open(dialog, page_->window(), options);
        return;
    }

    // Cannot verify: the head held and the one waiting longest for its proof.
    const std::optional<keylog::SignedHead> held = store.head(key);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    std::optional<KeyLogStore::Unproven> oldest;
    for (const KeyLogStore::Unproven& u : store.unproven(key)) {
        if (!keylog::cannotVerify(u.firstMs, u.failures, now)) continue;
        if (!oldest || u.firstMs < oldest->firstMs) oldest = u;
    }
    if (!held || !oldest) return;
    ui::Overlay::open(new KeyLogAlarmDialog(*held, oldest->head, oldest->firstMs, oldest->failures), page_->window(), options);
}

void KeyLogController::resolveByUser(const QString& id) {
    KeyLogStore& store = KeyLogStore::instance();
    const QByteArray key = serverKey();

    // A linked server's (17g-2): only these two heads, on this device. One against the head held here (not the
    // home server's view) follows that server's log from the head it showed, as for this server's own.
    for (const KeyLogStore::Contradiction& c : store.contradictions()) {
        if (c.id != id || c.serverKey == key) continue;
        const KeyLogStore::Contradiction resolved = c;
        const QList<keylog::SignedHead> held = store.remoteHeads(resolved.serverKey);
        if (!store.acknowledge(id)) return;
        qInfo() << "KeyLog: a linked server's contradiction was marked as resolved by the user";
        if (std::any_of(held.cbegin(), held.cend(), [&](const keylog::SignedHead& h) { return sameTree(h, resolved.held); }))
            store.rebaseRemoteHead(resolved.serverKey, resolved.other);
        refresh();
        return;
    }

    std::optional<KeyLogStore::Contradiction> resolved;
    for (const KeyLogStore::Contradiction& c : store.standing(key))
        if (c.id == id) resolved = c;

    // Only on this device, and only these two heads: any other contradiction raises the alarm again.
    const std::optional<keylog::SignedHead> held = store.head(key);
    if (!resolved || !store.acknowledge(id)) return;
    qInfo() << "KeyLog: a contradiction was marked as resolved by the user";

    // One the server itself showed against the head held (a reinstall, a backup put back): its explanation taken,
    // its log is followed from its head on, else every later head would contradict the old one again. For
    // OUT_OF_RANGE that is the smaller head (the larger is beyond the log it has); otherwise the one it showed.
    if (resolved->viaUserId.isEmpty() && held && sameTree(*held, resolved->held)) {
        const keylog::SignedHead& theirs = resolved->reason == KeyLogStore::Reason::Range && resolved->held.size < resolved->other.size
                                               ? resolved->held
                                               : resolved->other;
        if (!sameTree(theirs, *held)) {
            store.setHead(key, theirs);
            gossipSoon();
        }
    }
    refresh();
}

}
