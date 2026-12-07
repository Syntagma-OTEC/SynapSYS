#include "DmOutgoingRequests.h"
#include "DmSessionController.h"
#include "DmNames.h"

#include <algorithm>

#include <QDateTime>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/network/SocketManager.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/store/dm/DmSessionStore.h"
#include "src/store/dm/DmConversationState.h"
#include "src/store/dm/DmConversations.h"
#include "src/controllers/plexus/PlexusPeople.h"
#include "src/controllers/plexus/PlexusUi.h"
#include "src/controllers/core/UiController.h"
#include "src/network/wire/DmControl.h"

using synapsys::network::DmHandshakeService;
using synapsys::network::DmSessionStore;
using synapsys::network::DmConversationState;

namespace synapsys::controller {

void DmOutgoingRequests::requestStartDm(const QString& peerKey, const QString& username) {
    // Someone on a linked server is asked for by name, as New message does: their server hands out no keys by number.
    if (network::peer::isRemote(peerKey) && !dmconv::exists(owner_.session_->dmAccountId(), peerKey, owner_.ownUserId()) && !pending_.contains(peerKey)) {
        const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(peerKey));
        const QString name = username.isEmpty() ? network::PlexusPeersStore::instance().nameOf(peerKey) : username;
        if (server && !name.isEmpty()) owner_.lookup_.find(name, server->alias);
        return;
    }

    startDmRequest(peerKey, false);
}

void DmOutgoingRequests::startDmRequest(const QString& targetUserId, bool ephemeral) {
    if (targetUserId.isEmpty() || targetUserId == owner_.ownUserId()) return;

    if (dmconv::exists(owner_.session_->dmAccountId(), targetUserId, owner_.ownUserId()) || pending_.contains(targetUserId)) {
        emit owner_.conversationOpenRequested(targetUserId);
        return;
    }

    emit owner_.conversationUpsertRequested(targetUserId, dmnames::shown(targetUserId, owner_.uiController_->getUsersTreeModel()), DmConversationsModel::SessionState::Pending, ephemeral);
    owner_.trust_.refreshBadge(targetUserId);

    owner_.session_->setPendingOutgoingDmMode(targetUserId, ephemeral);
    emit owner_.conversationOpenRequested(targetUserId);

    owner_.socketManager_->requestPrekeyBundle(targetUserId);
}

void DmOutgoingRequests::sendRequest(const dmwire::Bundle& bundle, const DmHandshakeService::VerifiedBundle& verified, bool ephemeral) {
    const QString peerKey = bundle.userId;
    Request pending;
    pending.ephemeral = ephemeral;
    for (const network::DmDeviceBundle& part : verified.devices) {
        const QString device = QString::fromLatin1(part.deviceId);
        DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
            owner_.session_->dmIdentity().dhPrivateKey, bundle.dhPublicKey, part.spkPublicKey, !part.opkPublicKey.isEmpty(),
            part.opkPublicKey, ephemeral, owner_.session_->dmDeviceId(), device);
        pending.parts.insert(device, { result.sessionKey, part.spkPublicKey });
        owner_.socketManager_->sendDmRequest(peerKey, device, false, result.ephemeralPublicKey, part.spkKeyId,
                                             !part.opkPublicKey.isEmpty(), part.opkKeyId, ephemeral);
    }

    if (pending.parts.isEmpty()) {
        qWarning() << "DM request to" << peerKey << "not sent: no device of theirs can be reached yet";
        emit owner_.conversationRemoved(peerKey);
        owner_.prompts_->warn(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.title"),
                              QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.body"));
        return;
    }

    owner_.handledAt_.insert(peerKey, verified.list.version);
    pending_[peerKey] = pending;
    qInfo() << "DM request sent to" << pending.parts.size() << "device(s) of" << peerKey;
}

void DmOutgoingRequests::onAccepted(const QString& fromUserId) {
    Request* out = find(fromUserId);

    // Canceled here a moment ago, and the accept crossed the cancel: not taken, nothing made.
    if (plexusui::acceptAfterCancel(canceledAt_.value(fromUserId), QDateTime::currentMSecsSinceEpoch(), out != nullptr)) {
        qInfo() << "DM: an accept of" << fromUserId << "for a request canceled here; not taken";
        return;
    }

    // A linked server's person accepted a request another own device sent, and this device holds none of it (its
    // peer-pending word missed, or came after the sync log made the conversation): the conversation starts here as on
    // a first acceptance, and this device sets up its own sessions with their devices.
    const QString account = owner_.session_->dmAccountId();
    if (plexuspeople::acceptWithoutRequestHere(network::peer::isRemote(fromUserId), network::peer::isUnanswered(fromUserId),
                                               dmconv::exists(account, fromUserId, owner_.ownUserId()), DmSessionStore::existsAny(account, fromUserId),
                                               out != nullptr)
        == plexuspeople::AcceptStep::Adopt) {
        adoptAcceptElsewhere(fromUserId);
        return;
    }

    // To a linked server: an accept for a request that never went is nobody's (its sessions are stored already).
    if (!out || (out->remote && !out->firstSent)) return;

    Request p = pending_.take(fromUserId);

    // A friend request's conversation had no row while it waited, nor has one with no agreement yet: known before
    // the sessions below are stored (a quiet request's are stored already, so "a conversation here" says nothing).
    const bool rowless = plexusui::rowOnAccept(p.quiet, DmConversationState::exists(account, fromUserId));

    // Every device that was asked: the one that answered tells the others, which complete silently.
    try {
        for (auto it = p.parts.begin(); it != p.parts.end(); ++it) {
            DmSessionStore::store(account, fromUserId, it.key(), owner_.session_->dmMasterKey(),
                                  crypto::DmRatchet::initiator(it->sessionKey, it->peerSpkPublicKey));
            sodium_memzero(it->sessionKey.data(), static_cast<size_t>(it->sessionKey.size()));
        }
        DmConversationState::store(account, fromUserId, owner_.session_->dmMasterKey(),
                                   DmConversationState::State::withHistory(!p.ephemeral));
        if (p.remote) DmSessionStore::removePendingFirst(account, fromUserId);

        // It has one now; any other's is there already (an upsert leaves it as it is).
        if (rowless) {
            emit owner_.conversationUpsertRequested(fromUserId, dmnames::shown(fromUserId, owner_.uiController_->getUsersTreeModel()),
                                                    DmConversationsModel::SessionState::Active, p.ephemeral);
            owner_.trust_.refreshBadge(fromUserId);
        }

        // One's other devices: the request is over there too (they hold it as pending).
        if (p.remote && network::peer::isRemote(fromUserId)) emit owner_.remotePendingChanged(fromUserId, false);
        emit owner_.conversationSessionStateChanged(fromUserId, DmConversationsModel::SessionState::Active);
        emit owner_.dmSessionEstablished(fromUserId, p.ephemeral);
        emit owner_.outgoingRequestAccepted(fromUserId);
        owner_.takeParkedDevices(fromUserId);

        qInfo() << "DM request accepted by" << fromUserId;
    } catch (const std::exception& e) {
        qWarning() << "Failed to persist accepted session with" << fromUserId << ":" << e.what();
    }
}

void DmOutgoingRequests::adoptAcceptElsewhere(const QString& peer) {
    const QString account = owner_.session_->dmAccountId();
    try {
        if (!dmconv::exists(account, peer, owner_.ownUserId()))
            DmConversationState::store(account, peer, owner_.session_->dmMasterKey(), DmConversationState::State::withHistory(true));
        DmSessionStore::removePendingFirst(account, peer);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not take another device's accepted request:" << e.what();
        return;
    }

    // The row (made now, or kept closed from before) is Active, and this device's own sessions are set up.
    emit owner_.conversationUpsertRequested(peer, dmnames::shown(peer, owner_.uiController_->getUsersTreeModel()), DmConversationsModel::SessionState::Active, false);
    emit owner_.conversationSessionStateChanged(peer, DmConversationsModel::SessionState::Active);
    emit owner_.outgoingRequestAccepted(peer);
    owner_.trust_.refreshBadge(peer);
    owner_.takeParkedDevices(peer);
    qInfo() << "Plexus: another device's request was accepted by" << peer << "- taken here";
}

void DmOutgoingRequests::onRejected(const QString& fromUserId, const QString& fromDeviceId, const QString& reason) {
    const bool keys = reason == QLatin1String("KEYS");
    Request* out = find(fromUserId);

    // A silent device session its device could not answer: set up again at the next send.
    if (!out) {
        if (keys && DmSessionStore::exists(owner_.session_->dmAccountId(), fromUserId, fromDeviceId)) {
            DmSessionStore::remove(owner_.session_->dmAccountId(), fromUserId, fromDeviceId);
            owner_.invalidateSessions(fromUserId);
        }
        return;
    }

    // One device could not answer; the others still may.
    if (keys) {
        if (auto part = out->parts.find(fromDeviceId); part != out->parts.end()) {
            sodium_memzero(part->sessionKey.data(), static_cast<size_t>(part->sessionKey.size()));
            out->parts.erase(part);
        }
        if (!out->parts.isEmpty()) return;
    }

    const bool remote = out->remote;
    const bool quiet = out->quiet;
    wipe(fromUserId);
    if (remote) DmSessionStore::removePendingFirst(owner_.session_->dmAccountId(), fromUserId);
    if (remote && network::peer::isRemote(fromUserId)) emit owner_.remotePendingChanged(fromUserId, false);
    emit owner_.conversationDismissed(fromUserId);

    // A friend request had no row and asks nothing: it stays under Friends › Pending until the user cancels it.
    if (quiet) {
        qInfo() << "DM: a friend request to" << fromUserId << "could not be answered" << (keys ? "(keys)" : "(declined)");
        return;
    }

    QString displayName = dmnames::shown(fromUserId, owner_.uiController_->getUsersTreeModel());

    // Not declined: their device could not answer a request made with keys it no longer had.
    if (keys) {
        owner_.prompts_->info(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestRetry.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.dmRequestRetry.body").arg(displayName));
        return;
    }

    owner_.prompts_->info(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestDeclined.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.dmRequestDeclined.body").arg(displayName));
}

bool DmOutgoingRequests::outgoingRequestHere(const QString& peerUserId) {
    const QString account = owner_.session_->dmAccountId();
    if (account.isEmpty() || !network::peer::isKey(peerUserId)) return false;
    if (pending_.contains(peerUserId)) return true;

    // Kept on disk: a linked server's person's request, or a friend request to someone here.
    return DmSessionStore::pendingFirstExists(account, peerUserId);
}

bool DmOutgoingRequests::conversationAgreed(const QString& peer) {
    return plexusui::conversationAgreed(dmconv::exists(owner_.session_->dmAccountId(), peer, owner_.ownUserId()), outgoingRequestHere(peer));
}

bool DmOutgoingRequests::quietRequestTo(const QString& peer) {
    if (const Request* out = find(peer)) return out->quiet;

    // Kept on disk but not restorable into memory (its sessions gone): still a friend request's.
    bool quiet = false;
    if (DmSessionStore::pendingFirstExists(owner_.session_->dmAccountId(), peer))
        DmSessionStore::loadPendingFirst(owner_.session_->dmAccountId(), peer, owner_.session_->dmMasterKey(), nullptr, &quiet);
    return quiet;
}

void DmOutgoingRequests::askCancelRequest(const QString& peerUserId) {
    // A Pending row: a request out, here or (to someone here) from before a restart, which keeps it only in memory.
    if (!network::peer::isKey(peerUserId) || peerUserId == owner_.ownUserId()) return;

    // Neutral words: nobody is told; their name is shown as text only (the box is plain text).
    const QString account = owner_.session_->dmAccountId();
    const bool yes = owner_.prompts_->confirmDanger(QCoreApplication::translate("DmSessionController", "messageBox.cancelRequest.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.cancelRequest.body").arg(dmnames::shown(peerUserId, owner_.uiController_->getUsersTreeModel())),
        QCoreApplication::translate("DmSessionController", "button.cancelRequest"),
        QCoreApplication::translate("DmSessionController", "button.keepRequest"));
    if (yes && owner_.session_->dmAccountId() == account) cancelRequest(peerUserId);
}

void DmOutgoingRequests::cancelRequest(const QString& peerUserId) {
    if (!network::peer::isKey(peerUserId) || peerUserId == owner_.ownUserId() || owner_.session_->dmAccountId().isEmpty()) return;

    // Told to the server only when anything reached it: it drops the pair and tells the person's devices, whose
    // clients drop the request without a word.
    const bool remote = network::peer::isRemote(peerUserId);
    if (plexusui::cancelSendsEnd(remote, network::peer::isUnanswered(peerUserId), remote && requestOutstanding(peerUserId)))
        owner_.socketManager_->sendDmSessionEnd(peerUserId);

    dropOutgoingRequest(peerUserId);

    // An accept already on its way is not taken (onAccepted()).
    if (canceledAt_.size() >= 64 && !canceledAt_.contains(peerUserId)) canceledAt_.erase(canceledAt_.begin());
    canceledAt_.insert(peerUserId, QDateTime::currentMSecsSinceEpoch());

    // One's other devices: by a sealed marker, since there is no conversation to carry an ending.
    if (owner_.ownControlSender_) owner_.ownControlSender_(utils::DmControl::encodeRequestCanceled(peerUserId));
}

void DmOutgoingRequests::wipe(const QString& peerUserId) {
    if (auto it = pending_.find(peerUserId); it != pending_.end()) {
        for (auto& part : it->parts)
            if (!part.sessionKey.isEmpty()) sodium_memzero(part.sessionKey.data(), static_cast<size_t>(part.sessionKey.size()));
        pending_.erase(it);
    }
}

void DmOutgoingRequests::clear() {
    const QStringList peers = pending_.keys();
    for (const QString& peer : peers) wipe(peer);
}

void DmOutgoingRequests::dropOutgoingRequest(const QString& peerUserId) {
    const QString account = owner_.session_->dmAccountId();
    if (account.isEmpty()) return;

    // What the request kept in memory, its keys zeroed (as closeByServer() drops one).
    wipe(peerUserId);

    // What it kept on disk: the first message waiting or sent, the sessions made for it, the agreement.
    DmSessionStore::removePendingFirst(account, peerUserId);
    if (dmconv::exists(account, peerUserId, owner_.ownUserId())) dmconv::forget(account, peerUserId);
    owner_.session_->clearPendingOutgoingDmMode(peerUserId);

    // What the user wrote with it: a history holding only their own messages (nothing from the person, no line of an
    // earlier conversation) is the request's alone and goes, so a later request never shows them as sent.
    try {
        const auto records = network::DmHistoryStore::load(account, peerUserId, owner_.session_->dmMasterKey());
        const QString own = owner_.ownUserId();
        const bool onlyOwn = std::all_of(records.cbegin(), records.cend(),
                                         [&own](const auto& r) { return r.event.isEmpty() && r.fromUserId == own; });
        if (!records.isEmpty() && onlyOwn) network::DmHistoryStore::remove(account, peerUserId);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not read the history of the request canceled to" << peerUserId << "-" << e.what();
    }
    emit owner_.requestCanceled(peerUserId);
    emit owner_.conversationRemoved(peerUserId);
}

// --- Linked servers (Plexus) ---

void DmOutgoingRequests::setUpUnanswered(const QString& name, const QString& alias) {
    const QString account = owner_.session_->dmAccountId();
    const auto server = network::PlexusPeersStore::instance().byAlias(alias);
    if (!server || account.isEmpty() || owner_.session_->dmMasterKey().isEmpty()) return;
    const QString peer = network::peer::unansweredKey(server->tag, name);
    if (peer.isEmpty()) return;
    network::PlexusPeersStore::instance().noteName(peer, name);

    // Written to already: that conversation.
    if (dmconv::exists(account, peer, owner_.ownUserId()) || pending_.contains(peer)) {
        emit owner_.conversationOpenRequested(peer);
        emit owner_.lookup_.done(network::peer::shown(name, QString(), alias), dmwire::Lookup::Status::Found);
        return;
    }

    // Kept as a found one is, its first message waiting here; no sessions, no keys, nothing that could ever go out.
    if (!keepRemote(peer, false)) return;
    emit owner_.remoteNameLearned(peer, name);
    emit owner_.conversationOpenRequested(peer);
    emit owner_.lookup_.done(network::peer::shown(name, QString(), alias), dmwire::Lookup::Status::Found);
}

bool DmOutgoingRequests::requestOutstanding(const QString& peer) {
    const Request* out = find(peer);
    return out && out->remote && out->firstSent;
}

bool DmOutgoingRequests::keepFirstHere(const QString& peer) {
    Request* out = network::peer::isUnanswered(peer) ? find(peer) : nullptr;
    if (!out || !out->remote || out->firstSent) return false;

    // Kept as sent, as a found one's requests are once they went: the row stays a request after a restart too.
    try {
        DmSessionStore::storePendingFirst(owner_.session_->dmAccountId(), peer, owner_.session_->dmMasterKey(), {}, true);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not keep a first message:" << e.what();
        return false;
    }
    out->firstSent = true;
    emit owner_.remotePendingChanged(peer, true);
    return true;
}

void DmOutgoingRequests::takeRemotePendingElsewhere(const QString& peer, bool pending) {
    const QString account = owner_.session_->dmAccountId();
    if (!network::peer::isRemote(peer) || account.isEmpty() || owner_.session_->dmMasterKey().isEmpty()) return;

    const plexusui::Elsewhere step = plexusui::pendingElsewhere(pending, network::peer::isUnanswered(peer), find(peer) != nullptr,
                                                                DmSessionStore::existsAny(account, peer));
    if (step == plexusui::Elsewhere::Ignore) return;

    // Over on the other device: nothing outstanding here either.
    if (step == plexusui::Elsewhere::Clear) {
        pending_.remove(peer);
        DmSessionStore::removePendingFirst(account, peer);
        if (dmconv::exists(account, peer, owner_.ownUserId()))
            emit owner_.conversationSessionStateChanged(peer, DmConversationsModel::SessionState::Active);
        return;
    }

    // Kept as the sending device keeps it once its request went. A row made already (the sync log's copy of the first
    // message may come first) is not changed by the upsert.
    if (keepRemote(peer, true)) emit owner_.conversationSessionStateChanged(peer, DmConversationsModel::SessionState::Pending);
}

bool DmOutgoingRequests::keepRemote(const QString& peer, bool sent) {
    // An agreement (so it is a conversation, after a restart too) and the first message's mark (so it stays a request).
    const QString account = owner_.session_->dmAccountId();
    try {
        if (!dmconv::exists(account, peer, owner_.ownUserId()))
            DmConversationState::store(account, peer, owner_.session_->dmMasterKey(), DmConversationState::State{});
        DmSessionStore::storePendingFirst(account, peer, owner_.session_->dmMasterKey(), {}, sent);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not keep a request:" << e.what();
        return false;
    }
    Request pending;
    pending.remote = true;
    pending.firstSent = sent;
    pending_.insert(peer, pending);
    emit owner_.conversationUpsertRequested(peer, dmnames::shown(peer, owner_.uiController_->getUsersTreeModel()), DmConversationsModel::SessionState::Pending, false);
    owner_.trust_.refreshBadge(peer);
    return true;
}

QHash<QString, DmOutgoingRequests::Request::RemotePart> DmOutgoingRequests::loadFirst(const QString& peer, bool* sent, bool* quiet) const {
    const QString account = owner_.session_->dmAccountId();
    QHash<QString, Request::RemotePart> parts;
    for (const DmSessionStore::FirstPart& p : DmSessionStore::loadPendingFirst(account, peer, owner_.session_->dmMasterKey(), sent, quiet))
        if (DmSessionStore::exists(account, peer, p.deviceId))
            parts.insert(p.deviceId, { p.ephemeralPublicKey, p.spkKeyId, p.hasOpk, p.opkKeyId });
    return parts;
}

void DmOutgoingRequests::keepFirst(const QString& peer, const QHash<QString, Request::RemotePart>& parts, bool sent, bool quiet) {
    QList<DmSessionStore::FirstPart> kept;
    for (auto part = parts.constBegin(); part != parts.constEnd(); ++part)
        kept.append({ part.key(), part->ephemeralPublicKey, part->spkKeyId, part->hasOpk, part->opkKeyId });
    DmSessionStore::storePendingFirst(owner_.session_->dmAccountId(), peer, owner_.session_->dmMasterKey(), kept, sent, quiet);
}

bool DmOutgoingRequests::reopenFirst(const QString& peer) {
    const QString account = owner_.session_->dmAccountId();
    if (!network::peer::isRemote(peer) || network::peer::isUnanswered(peer) || account.isEmpty()) return false;
    Request* out = find(peer);
    if (!out || !out->remote || !out->firstSent) return false;

    // The device requests as they went, kept beside the "sent" mark, while their sessions are still held.
    bool sent = false;
    const QHash<QString, Request::RemotePart> parts = loadFirst(peer, &sent);
    if (!sent || parts.isEmpty()) return false;

    try {
        keepFirst(peer, parts, false, out->quiet);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not make a request wait for its first message again:" << e.what();
        return false;
    }
    out->firstSent = false;
    out->remoteParts = parts;
    return true;
}

void DmOutgoingRequests::makeSessions(const dmwire::Bundle& bundle, const DmHandshakeService::VerifiedBundle& verified, bool quiet, bool oneTime) {
    const QString peer = bundle.userId;
    const QString account = owner_.session_->dmAccountId();
    Request pending;
    pending.remote = true;
    pending.quiet = quiet;
    for (const network::DmDeviceBundle& part : verified.devices) {
        const QString device = QString::fromLatin1(part.deviceId);
        const bool opk = oneTime && !part.opkPublicKey.isEmpty();
        DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
            owner_.session_->dmIdentity().dhPrivateKey, bundle.dhPublicKey, part.spkPublicKey, opk,
            opk ? part.opkPublicKey : QByteArray(), false, owner_.session_->dmDeviceId(), device);
        DmSessionStore::store(account, peer, device, owner_.session_->dmMasterKey(),
                              crypto::DmRatchet::initiator(result.sessionKey, part.spkPublicKey));
        sodium_memzero(result.sessionKey.data(), static_cast<size_t>(result.sessionKey.size()));
        pending.remoteParts.insert(device, { result.ephemeralPublicKey, part.spkKeyId, opk, oneTime ? part.opkKeyId : 0 });
    }
    if (pending.remoteParts.isEmpty()) throw std::runtime_error("no device of theirs can be reached");

    // Kept sealed beside the sessions: after a restart the first message still goes with the requests.
    keepFirst(peer, pending.remoteParts, false, quiet);
    pending_.insert(peer, pending);
    owner_.handledAt_.insert(peer, verified.list.version);
    owner_.stale_.remove(peer);
}

void DmOutgoingRequests::setUpRemote(const dmwire::Bundle& bundle, bool quiet) {
    const QString peer = bundle.userId;
    const QString account = owner_.session_->dmAccountId();
    const QString name = network::PlexusPeersStore::instance().nameOf(peer);
    const QString alias = [&] {
        const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(peer));
        return server ? server->alias : QString();
    }();
    const auto friendDone = [&](dmwire::Lookup::Status status, const QString& who) {
        if (quiet) emit owner_.lookup_.friendDone(name, alias, who, int(status));
    };
    if (!network::peer::isRemote(peer) || account.isEmpty() || owner_.session_->dmMasterKey().isEmpty()) {
        friendDone(dmwire::Lookup::Status::Other, QString());
        return;
    }

    // Talked to already, or a request on its way: that conversation (a friend request goes in it).
    if (dmconv::exists(account, peer, owner_.ownUserId()) || pending_.contains(peer)) {
        if (quiet) friendDone(dmwire::Lookup::Status::Found, peer);
        else emit owner_.conversationOpenRequested(peer);
        return;
    }

    const QString address = dmnames::shown(peer, owner_.uiController_->getUsersTreeModel());
    try {
        // Their server's key is pinned by its fingerprint at home; its key log head was just checked by MessageController.
        const DmHandshakeService::VerifiedBundle verified = DmSessionController::verifyLogged(bundle, owner_.socketManager_->serverKeyOf(peer));

        const bool changed = network::DmPeerIdentityStore::check(account, peer, owner_.session_->dmMasterKey(), bundle.dhPublicKey,
                                                                 bundle.signPublicKey)
                             == network::DmPeerIdentityStore::Trust::Changed;
        if (!owner_.trust_.trustIdentity(peer, bundle.dhPublicKey, bundle.signPublicKey)) {
            friendDone(dmwire::Lookup::Status::Other, QString());
            return;
        }
        if (changed) DmSessionStore::removeAll(account, peer);
        if (!owner_.keepList(peer, verified.list).accepted()) {
            friendDone(dmwire::Lookup::Status::Other, QString());
            return;
        }

        // One session per device of theirs, made now and stored: the first message goes through them with
        // the requests. Strangers' bundles carry no one-time prekeys.
        makeSessions(bundle, verified, quiet, true);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: the keys of" << peer << "could not be used:" << e.what();
        if (quiet) friendDone(dmwire::Lookup::Status::Other, QString());
        else emit owner_.lookup_.done(address, dmwire::Lookup::Status::Other);
        return;
    }

    // One's other devices learn the name.
    if (!name.isEmpty()) emit owner_.remoteNameLearned(peer, name);

    // A friend request: no row and nothing opened; the friend request itself is the first message.
    if (quiet) {
        friendDone(dmwire::Lookup::Status::Found, peer);
        return;
    }

    // Open, waiting for the first message: it goes with the request.
    emit owner_.conversationUpsertRequested(peer, address, DmConversationsModel::SessionState::Pending, false);
    owner_.trust_.refreshBadge(peer);
    emit owner_.conversationOpenRequested(peer);
    emit owner_.lookup_.done(address, dmwire::Lookup::Status::Found);
}

bool DmOutgoingRequests::awaitingFirst(const QString& peer) {
    const Request* out = find(peer);
    return out && out->remote && !out->firstSent;
}

DmOutgoingRequests::Request* DmOutgoingRequests::find(const QString& peer) {
    if (const auto it = pending_.find(peer); it != pending_.end()) return &*it;

    // Made ready before a restart: read back from where makeSessions() kept it. Someone here only for a friend request.
    const QString account = owner_.session_->dmAccountId();
    if (!network::peer::isKey(peer) || account.isEmpty() || !DmSessionStore::pendingFirstExists(account, peer)) return nullptr;

    Request pending;
    pending.remote = true;
    bool sent = false;
    pending.remoteParts = loadFirst(peer, &sent, &pending.quiet);
    pending.firstSent = sent;

    // Went before the restart: waiting for the accept, which completes it. An address nobody was found at: waiting for
    // its first message, which stays here.
    if (sent || network::peer::isUnanswered(peer)) pending.remoteParts.clear();
    else if (pending.remoteParts.isEmpty()) return nullptr;
    return &*pending_.insert(peer, pending);
}

bool DmOutgoingRequests::sendRemoteFirst(const QString& peer, const QJsonObject& first) {
    Request* out = find(peer);
    if (!out || !out->remote || out->firstSent || first.isEmpty()) return false;

    // One request per device of theirs, each carrying the same first message (their server hands each device its key).
    // Committed only when every one went; otherwise everything stays as it was and the send fails.
    bool all = true;
    for (auto part = out->remoteParts.constBegin(); part != out->remoteParts.constEnd(); ++part)
        all = owner_.socketManager_->sendDmRequest(peer, part.key(), false, part->ephemeralPublicKey, part->spkKeyId, part->hasOpk,
                                                   part->opkKeyId, false, false, first) && all;
    if (!all) {
        qWarning() << "Plexus: not every request to" << peer << "could go; the first message waits";
        return false;
    }

    // Sent, kept as sent (with the device requests, for a Retry of the first message): an accept after a
    // restart still completes it, and the row stays a request till then.
    try {
        keepFirst(peer, out->remoteParts, true, out->quiet);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not record that the request to" << peer << "went:" << e.what();
    }
    out->firstSent = true;
    out->remoteParts.clear();
    qInfo() << "DM: the request went to" << peer << "with its first message";

    // One's other devices keep it as "Request sent"; a friend request has no such row anywhere: they
    // take the conversation once it is accepted (adoptAcceptElsewhere()).
    if (network::peer::isRemote(peer) && !out->quiet) emit owner_.remotePendingChanged(peer, true);
    return true;
}

// --- Friends ---

void DmOutgoingRequests::pinFriend(const QString& key, const QByteArray& linkFp) {
    if (!linkFp.isEmpty()) friendPins_.insert(key, linkFp);
    else friendPins_.remove(key);
    while (friendPins_.size() > 64) friendPins_.erase(friendPins_.begin());
}

void DmOutgoingRequests::friendFailed(const QString& peer, const QString& error) {
    if (!friendFirst_.remove(peer)) return;
    friendPins_.remove(peer);
    emit owner_.friendFirstFailed(peer, error);
}

void DmOutgoingRequests::startFriendRequest(const QString& peerKey, const QByteArray& linkFp) {
    const QString account = owner_.session_->dmAccountId();
    if (!model::ids::isUserId(peerKey) || peerKey == owner_.ownUserId() || account.isEmpty()) return;

    // Waiting for its first message already (an earlier try): it may go now.
    if (const Request* out = find(peerKey)) {
        if (out->remote && !out->firstSent) emit owner_.friendFirstReady(peerKey);
        else emit owner_.friendFirstFailed(peerKey, QStringLiteral("PENDING"));
        return;
    }

    // A conversation already: the friend request goes in it (FriendsController sends it there).
    if (dmconv::exists(account, peerKey, owner_.ownUserId())) {
        emit owner_.friendFirstReady(peerKey);
        return;
    }

    friendFirst_.insert(peerKey);
    while (friendFirst_.size() > 64) friendFirst_.erase(friendFirst_.begin());
    pinFriend(peerKey, linkFp);
    owner_.socketManager_->requestPrekeyBundle(peerKey);
}

void DmOutgoingRequests::setUpLocalFirst(const dmwire::Bundle& bundle, const DmHandshakeService::VerifiedBundle& verified) {
    const QString peer = bundle.userId;

    // Written to meanwhile: the friend request goes in that conversation.
    if (dmconv::exists(owner_.session_->dmAccountId(), peer, owner_.ownUserId()) || pending_.contains(peer)) {
        emit owner_.friendFirstReady(peer);
        return;
    }

    try {
        // One session per device of theirs, made now and stored, as for a linked server's person: the friend request
        // goes through them with the requests. No one-time prekeys: their devices read it before accepting.
        makeSessions(bundle, verified, true, false);
    } catch (const std::exception& e) {
        qWarning() << "DM: a friend request to" << peer << "could not be set up:" << e.what();
        emit owner_.friendFirstFailed(peer, QStringLiteral("INVALID_BUNDLE"));
        return;
    }
    emit owner_.friendFirstReady(peer);
}

}
