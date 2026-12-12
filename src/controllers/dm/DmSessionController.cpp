#include "DmSessionController.h"
#include "DmNames.h"

#include <QDebug>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QDateTime>
#include <QTimer>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/shared/SecureProtocol.h"
#include "src/model/PeerRef.h"
#include "src/network/SocketManager.h"
#include "src/crypto/DmHandshakeService.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/store/dm/DmSessionStore.h"
#include "src/store/dm/DmConversationState.h"
#include "src/controllers/plexus/PlexusPeople.h"
#include "src/controllers/plexus/PlexusUi.h"
#include "src/crypto/DeviceList.h"
#include "src/crypto/ContactLink.h"
#include "src/store/FirstContactStore.h"
#include "src/network/wire/DmEnvelope.h"
#include "src/store/dm/DmConversations.h"
#include "src/network/wire/DmControl.h"
#include "src/controllers/session/AppLockController.h"
#include "src/controllers/chat/MessageController.h"
#include "src/controllers/core/UiController.h"
#include "src/controllers/dm/IDmKeyStore.h"
#include "src/ui/dm/DmConversationsView.h"
#include "src/ui/people/UsersTreeModel.h"
#include "ui_chatPage.h"

using synapsys::network::DmHandshakeService;
using synapsys::network::DmSessionStore;
using synapsys::network::DmConversationState;
using synapsys::network::DeviceList;

namespace synapsys::controller {

DmSessionController::DmSessionController(
    session::ClientSession* session,
    MessageController*      messageController,
    UiController*           uiController,
    network::SocketManager* socketManager,
    IDmKeyStore*            keyStore,
    ui::IUserPrompts*       prompts,
    Ui::ChatPage*         ui,
    QObject*                parent
)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      uiController_(uiController),
      socketManager_(socketManager),
      keyStore_(keyStore),
      prompts_(prompts),
      ui_(ui)
{
    Q_ASSERT(session_);
    Q_ASSERT(messageController_);
    Q_ASSERT(uiController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(keyStore_);
    Q_ASSERT(prompts_);
    Q_ASSERT(ui_);
}

void DmSessionController::restoreConversations() {
    if (session_->dmAccountId().isEmpty() || session_->dmMasterKey().isEmpty()) return;

    // One read of the pinned peers for every row, not one per conversation.
    const QSet<QString> verified = network::DmPeerIdentityStore::verifiedPeers(session_->dmAccountId(), session_->dmMasterKey());
    trust_.reportDamaged();

    // Every conversation, whether or not sessions with the person's devices are held yet.
    for (const QString& peer : dmconv::peers(session_->dmAccountId(), ownUserId())) {
        bool readable = true;
        const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peer, session_->dmMasterKey(), &readable);
        if (!readable) {
            qWarning() << "DM: not restoring the conversation with" << peer << "- its agreement does not open";
            continue;
        }

        // One whose first message has not gone yet (a lookup before a restart) is still a request to write. A friend
        // request's waits for its answer without a row, as it did before the restart.
        const bool waitsForFirst = DmSessionStore::pendingFirstExists(session_->dmAccountId(), peer);
        bool quiet = false;
        if (waitsForFirst) DmSessionStore::loadPendingFirst(session_->dmAccountId(), peer, session_->dmMasterKey(), nullptr, &quiet);

        // Its request as it stood (sent or still waiting for its first message), so the row says "Request sent"
        // before the conversation is opened.
        if (waitsForFirst) outgoing_.find(peer);
        const plexusui::RestoredRow row = plexusui::restoredRow(waitsForFirst, quiet);
        if (row == plexusui::RestoredRow::None) continue;
        emit conversationUpsertRequested(peer, dmnames::shown(peer, uiController_->getUsersTreeModel()),
                                         row == plexusui::RestoredRow::Pending ? DmConversationsModel::SessionState::Pending
                                                                               : DmConversationsModel::SessionState::Active,
                                         state.ephemeral());
        emit trust_.verifiedChanged(peer, verified.contains(peer));

        // Read ahead on another thread, so the first message or the first
        // open of a long history is not read, unsealed and parsed here.
        network::DmHistoryStore::prefetch(session_->dmAccountId(), peer, session_->dmMasterKey());
    }

    // Requests held until verified, under Requests: rows of their own, never a conversation.
    for (const auto& held : network::FirstContactStore::instance().held()) {
        if (dmconv::exists(session_->dmAccountId(), held.fromUserId, ownUserId())) continue;

        // A friend request shows under Friends; one with a first message not read yet waits for its preview.
        if (gates_.friendRequestFrom(held.fromUserId)) continue;
        if (!held.first.isEmpty() && held.preview.isEmpty() && !held.hasOpk) {
            hiddenHeld_.insert(held.fromUserId);
            continue;
        }
        emit conversationUpsertRequested(held.fromUserId, dmnames::shown(held.fromUserId, uiController_->getUsersTreeModel()),
                                         DmConversationsModel::SessionState::Held, held.ephemeral);
    }

    // Held requests from linked servers whose preview could not be opened before: asked again.
    retryPreviews();
}

void DmSessionController::connectSignals() {
    connect(messageController_, &MessageController::prekeyBundleReceived,
        this, &DmSessionController::onPrekeyBundleReceived);
    connect(messageController_, &MessageController::prekeyBundleFailed,
        this, &DmSessionController::onPrekeyBundleFailed);
    connect(messageController_, &MessageController::dmIdentityReceived,
        this, &DmSessionController::onDmIdentityReceived);
    connect(messageController_, &MessageController::dmIdentityFailed,
        this, &DmSessionController::onDmIdentityFailed);
    connect(messageController_, &MessageController::dmRequestReceived,
        this, &DmSessionController::onDmRequestReceived);
    connect(messageController_, &MessageController::dmRequestAccepted, this, [this](const QString& from) { outgoing_.onAccepted(from); });
    connect(messageController_, &MessageController::dmRequestRejected, this,
            [this](const QString& from, const QString& device, const QString& reason) { outgoing_.onRejected(from, device, reason); });
    connect(messageController_, &MessageController::dmSessionEnded, this, [this](const QString& from, const QString& to) {
        // One's own device's ending is read from its sealed marker, not from here; but a request it canceled
        // has no conversation to carry one: a request of this account still out to that person goes here too.
        if (to.isEmpty()) onDmSessionEndNoticed(from);
        else if (from == ownUserId()) outgoing_.takeCanceledElsewhere(to);
    });
    connect(messageController_, &MessageController::deviceFrame, this, &DmSessionController::onDeviceFrame);
    connect(messageController_, &MessageController::dmRequestGone, this, &DmSessionController::onRequestGone);

    // Lookups typed before the linked servers were known go once they are.
    connect(messageController_, &MessageController::plexusPeersAnswered, this, [this] {
        if (!lookup_.waiting_.isEmpty()) lookup_.flushWaiting(false);
    });

    // What was asked on a connection that ended is answered on none: asked again when needed.
    connect(socketManager_, &network::SocketManager::connectionEnded, this, [this] {
        bundleWanted_.clear();
        listWanted_.clear();

        // A first-contact check waiting on this connection is not answered on the next (FirstContactController says so).
        trust_.wanted_.clear();

        // Lookups and previews asked on it are not answered either: a preview is asked again when the row is picked.
        lookup_.typed_.clear();
        previewWanted_.clear();
        previewAsked_.clear();
    });

    connect(ui_->dmConversationsView, &DmConversationsView::endSessionRequested,
        this, &DmSessionController::endDmSession);
    connect(ui_->dmConversationsView, &DmConversationsView::cancelRequestRequested, this,
            [this](const QString& peer) { outgoing_.askCancelRequest(peer); });
    connect(ui_->dmConversationsView, &DmConversationsView::verifyIdentityRequested,
        &trust_, &DmPeerTrust::showWords);
}

// --- First contact ---

void DmSessionController::holdRequest(const QString& fromUserId) {
    const auto it = pendingIncomingDmRequests_.constFind(fromUserId);
    if (it == pendingIncomingDmRequests_.constEnd()) return;

    // Kept on this device, the frame let go: a frame held unanswered would hold back every later one.
    network::FirstContactStore::HeldRequest held;
    held.fromUserId = fromUserId;
    held.fromDeviceId = it->fromDeviceId;
    held.ephemeralPublicKey = it->ephemeralPublicKey;
    held.spkKeyId = it->spkKeyId;
    held.hasOpk = it->hasOpk;
    held.opkKeyId = it->opkKeyId;
    held.receivedMs = QDateTime::currentMSecsSinceEpoch();
    held.ephemeral = it->ephemeral;
    held.replaces = it->replaces;
    network::FirstContactStore::instance().hold(held);
    finishRequest(fromUserId);

    qInfo() << "DM request from" << fromUserId << "held until verified";
    emit conversationUpsertRequested(fromUserId, dmnames::shown(fromUserId, uiController_->getUsersTreeModel()), DmConversationsModel::SessionState::Held, held.ephemeral);
    emit requestHeld(fromUserId);
}

void DmSessionController::acceptHeld(const QString& peerKey) {
    auto& store = network::FirstContactStore::instance();
    const std::optional<network::FirstContactStore::HeldRequest> held = store.heldFrom(peerKey);
    if (!held) return;

    // Held on (with its first message) until the session is made: an identity that does not come, or does not
    // check out, leaves it as it was, with Accept to try again.
    store.setAcceptFailed(peerKey, false);

    // As a request accepted by the user: its identity asked for, and completed when it comes.
    PendingIncomingDmRequest p;
    p.fromHeld = true;
    p.fromDeviceId = held->fromDeviceId;
    p.ephemeralPublicKey = held->ephemeralPublicKey;
    p.spkKeyId = held->spkKeyId;
    p.hasOpk = held->hasOpk;
    p.opkKeyId = held->opkKeyId;
    p.ephemeral = held->ephemeral;
    p.replaces = held->replaces;
    p.first = held->first;
    p.accepted = true;
    pendingIncomingDmRequests_[peerKey] = p;
    socketManager_->requestDmIdentity(peerKey);
}

void DmSessionController::declineHeld(const QString& peerKey) {
    auto& store = network::FirstContactStore::instance();
    const std::optional<network::FirstContactStore::HeldRequest> held = store.heldFrom(peerKey);
    if (!held) return;
    store.drop(peerKey);

    // From a linked server, Delete is silent: the home server drops its row and relays
    // nothing, so the sender never learns it was seen.
    socketManager_->sendDmRequestReject(peerKey, held->fromDeviceId);
    if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(peerKey, false));
    afterDecline(peerKey);
}

void DmSessionController::afterDecline(const QString& peerKey) {
    // No conversation here: the row goes. One still here: Active again, so a forged or repeated request never hides it.
    if (plexuspeople::afterDecline(dmconv::exists(session_->dmAccountId(), peerKey, ownUserId())) == plexuspeople::AfterDecline::RemoveRow)
        emit conversationRemoved(peerKey);
    else
        emit conversationSessionStateChanged(peerKey, DmConversationsModel::SessionState::Active);
}

DmHandshakeService::VerifiedBundle DmSessionController::verifyLogged(const dmwire::Bundle& bundle, const QByteArray& serverKey) {
    const DmHandshakeService::VerifiedBundle verified = DmHandshakeService::verifyBundle(
        serverKey, network::peer::userIdOf(bundle.userId).toUtf8(), bundle.dhPublicKey, bundle.signPublicKey, bundle.list,
        bundle.devices, bundle.timestampMs, bundle.serverSignature);

    // In the key log, under a head the server signed: without that, as good as a bad signature.
    if (!dmwire::bundleLogged(bundle, serverKey)) throw std::runtime_error("the bundle is not proven in its server's key log");
    return verified;
}

QString DmSessionController::ownUserId() const {
    return QString::number(session_->user().userId());
}

// --- Device sessions ---

bool DmSessionController::sessionsReady(const QString& peerKey) const {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || peerKey.isEmpty() || bundleWanted_.contains(peerKey) || stale_.contains(peerKey)) return false;

    const std::optional<DeviceList> list = DeviceList::cached(account, peerKey, session_->dmMasterKey());
    if (!list) return false;

    // Handled at this version this login: what the bundle had is all there is, sessions or none.
    const auto handled = handledAt_.constFind(peerKey);
    if (handled != handledAt_.constEnd() && *handled == list->version) return true;

    // After a restart: the sessions held, if any device on the list kept has one.
    const bool own = peerKey == ownUserId();
    const QStringList held = dmwire::targets(DmSessionStore::devices(account, peerKey), list->ids,
                                             own ? session_->dmDeviceId() : QString());
    if (own && list->ids.size() == 1 && list->ids.first() == session_->dmDeviceId()) return true;
    return !held.isEmpty();
}

void DmSessionController::prepareSessions(const QString& peerKey) {
    if (peerKey.isEmpty() || bundleWanted_.contains(peerKey) || session_->dmAccountId().isEmpty()) return;
    bundleWanted_.insert(peerKey);
    socketManager_->requestPrekeyBundle(peerKey);
}

void DmSessionController::invalidateSessions(const QString& peerKey) {
    if (peerKey.isEmpty()) return;
    stale_.insert(peerKey);
    handledAt_.remove(peerKey);
}

void DmSessionController::resetDeviceSession(const QString& peerKey, const QString& deviceId) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || peerKey.isEmpty() || deviceId.isEmpty()) return;

    // Its next request replaces what the device holds, whatever that is.
    DmSessionStore::remove(account, peerKey, deviceId);
    replacing_.insert(peerKey + QLatin1Char('/') + deviceId);
    while (replacing_.size() > 256) replacing_.erase(replacing_.begin());

    invalidateSessions(peerKey);
    prepareSessions(peerKey);
}

DeviceList::Update DmSessionController::keepList(const QString& peerKey, const DeviceList& list) {
    const QString account = session_->dmAccountId();
    const DeviceList::Update update = DeviceList::remember(account, peerKey, session_->dmMasterKey(), list);
    if (!update.accepted()) {
        qWarning() << "DM: refusing a device list for" << peerKey << "older than one already seen (status"
                   << int(update.status) << ")";
        return update;
    }

    // A device no longer listed has no session any more: whatever it still
    // holds, nothing new is sealed for it.
    for (const QString& device : DmSessionStore::devices(account, peerKey)) {
        if (list.contains(device)) continue;
        DmSessionStore::remove(account, peerKey, device);
        qInfo() << "DM: dropped the session with a removed device of" << peerKey;
    }

    // A session set up before its device was listed stays only if it is listed now.
    if (auto it = unlistedSessions_.find(peerKey); it != unlistedSessions_.end()) {
        it->clear();
        unlistedSessions_.erase(it);
    }
    return update;
}

int DmSessionController::setUpDeviceSessions(const QString& peerKey, const QByteArray& dhPublicKey,
                                             const DmHandshakeService::VerifiedBundle& verified) {
    const QString account = session_->dmAccountId();
    const QString ownDevice = session_->dmDeviceId();
    int started = 0;

    for (const network::DmDeviceBundle& part : verified.devices) {
        const QString device = QString::fromLatin1(part.deviceId);
        if (device == ownDevice || DmSessionStore::exists(account, peerKey, device)) continue;

        try {
            // Silent: the conversation is agreed already, or these are one's own devices.
            // The mode lives in the conversation's agreement, not in each device's key.
            DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
                session_->dmIdentity().dhPrivateKey, dhPublicKey, part.spkPublicKey, !part.opkPublicKey.isEmpty(),
                part.opkPublicKey, false, ownDevice, device);

            // Used at once: the responder completes on the request, which reaches it before the message.
            DmSessionStore::store(account, peerKey, device, session_->dmMasterKey(),
                                  crypto::DmRatchet::initiator(result.sessionKey, part.spkPublicKey));
            sodium_memzero(result.sessionKey.data(), static_cast<size_t>(result.sessionKey.size()));

            // One this device dropped: the other side takes this one over, rather than keeping both.
            const bool replaces = replacing_.remove(peerKey + QLatin1Char('/') + device);
            socketManager_->sendDmRequest(peerKey, device, true, result.ephemeralPublicKey, part.spkKeyId,
                                          !part.opkPublicKey.isEmpty(), part.opkKeyId, false, replaces);
            ++started;
        } catch (const std::exception& e) {
            qWarning() << "DM: could not set up a session with a device of" << peerKey << "-" << e.what();
        }
    }
    return started;
}

void DmSessionController::onPrekeyBundleReceived(const dmwire::Bundle& bundle) {
    const QString peerKey = bundle.userId;
    const bool own = peerKey == ownUserId();
    const bool newConversation = !own && session_->hasPendingOutgoingDmMode(peerKey);
    const bool forSessions = bundleWanted_.contains(peerKey);
    const bool friendFirst = !own && !newConversation && outgoing_.friendFirst_.contains(peerKey);
    const QByteArray friendPin = friendFirst ? outgoing_.friendPins_.take(peerKey) : QByteArray();

    // Only for someone this side asked about: a bundle nobody asked for
    // would otherwise start a conversation, or a session, on the server's say-so.
    if (!newConversation && !forSessions && !friendFirst) {
        qWarning() << "Ignoring a prekey bundle for" << peerKey << "that was not asked for";
        return;
    }
    bundleWanted_.remove(peerKey);

    const auto failSessions = [&](const QString& why) {
        if (newConversation) emit conversationRemoved(peerKey);
        if (forSessions) emit deviceSessionsFailed(peerKey, why);
        if (friendFirst) outgoing_.friendFailed(peerKey, why);
    };

    // Their server's key: this one's, or the linked server's they are on.
    const QByteArray serverKey = socketManager_->serverKeyOf(peerKey);
    if (serverKey.isEmpty() || session_->dmAccountId().isEmpty()) {
        qWarning() << "No pinned server key or vault, refusing prekey bundle for" << peerKey;
        if (newConversation) session_->clearPendingOutgoingDmMode(peerKey);
        failSessions(QStringLiteral("NO_VAULT"));
        return;
    }

    if (newConversation) session_->clearPendingOutgoingDmMode(peerKey);

    try {
        const DmHandshakeService::VerifiedBundle verified = verifyLogged(bundle, serverKey);

        // One's own: the keys this device holds, or the server is making them up.
        // Anyone else's: pinned, or asked about.
        if (own) {
            if (bundle.dhPublicKey != session_->dmIdentity().dhPublicKey
                || bundle.signPublicKey != session_->dmIdentity().signPublicKey)
                throw std::runtime_error("own bundle carries other identity keys");
        } else {
            // A friend request from a contact link: keys that are not the link's are refused before anything is
            // pinned, as opening the link refuses them.
            if (!friendPin.isEmpty() && !network::contact::identityMatches(friendPin, bundle.dhPublicKey, bundle.signPublicKey)) {
                qWarning() << "DM: the keys found for" << peerKey << "are not the contact link's; nothing pinned";
                failSessions(QStringLiteral("KEY_MISMATCH"));
                return;
            }

            const bool changed = network::DmPeerIdentityStore::check(session_->dmAccountId(), peerKey, session_->dmMasterKey(),
                                                                     bundle.dhPublicKey, bundle.signPublicKey)
                                 == network::DmPeerIdentityStore::Trust::Changed;
            if (!trust_.trustIdentity(peerKey, bundle.dhPublicKey, bundle.signPublicKey)) {
                failSessions(QStringLiteral("UNTRUSTED"));
                return;
            }

            // New identity keys: every session with the old ones is of no use.
            if (changed) DmSessionStore::removeAll(session_->dmAccountId(), peerKey);
        }

        // Never an older list than one seen before: a server hiding a device, or bringing a removed one back.
        if (!keepList(peerKey, verified.list).accepted()) {
            failSessions(QStringLiteral("STALE_LIST"));
            return;
        }

        // A friend request: sessions made at once, the request itself to go with its first message.
        if (friendFirst) {
            outgoing_.friendFirst_.remove(peerKey);
            outgoing_.setUpLocalFirst(bundle, verified);
            if (forSessions) emit deviceSessionsReady(peerKey);
            return;
        }

        if (!newConversation) {
            const int started = setUpDeviceSessions(peerKey, bundle.dhPublicKey, verified);
            stale_.remove(peerKey);
            handledAt_.insert(peerKey, verified.list.version);
            if (started > 0) emit deviceSessionsStarted(peerKey);
            emit deviceSessionsReady(peerKey);
            return;
        }

        // A new conversation: the person is asked once per device of theirs; any one answers.
        outgoing_.sendRequest(bundle, verified);
    } catch (const std::exception& e) {
        qWarning() << "Failed to use the prekey bundle of" << peerKey << ":" << e.what();
        failSessions(QStringLiteral("INVALID_BUNDLE"));
    }
}

void DmSessionController::onPrekeyBundleFailed(const QString& peerKey, const QString& error) {
    outgoing_.friendFailed(peerKey, error);

    if (bundleWanted_.remove(peerKey)) {
        // One's own list with no other device: there is nobody else to reach.
        if (peerKey == ownUserId() && error == QLatin1String("NO_PREKEY_BUNDLE")) {
            const auto list = DeviceList::cached(session_->dmAccountId(), peerKey, session_->dmMasterKey());
            if (list) {
                stale_.remove(peerKey);
                handledAt_.insert(peerKey, list->version);
                emit deviceSessionsReady(peerKey);
                return;
            }
        }
        qWarning() << "Prekey bundle fetch for device sessions failed for" << peerKey << ":" << error;
        emit deviceSessionsFailed(peerKey, error);
        return;
    }

    if (!session_->hasPendingOutgoingDmMode(peerKey)) return;

    session_->clearPendingOutgoingDmMode(peerKey);
    qWarning() << "Prekey bundle fetch failed for" << peerKey << ":" << error;
    emit conversationRemoved(peerKey);

    QString reason = (error == "RATE_LIMITED")
        ? QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.rateLimited")
        : QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.body");
    prompts_->warn(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.title"), reason);
}

void DmSessionController::onDeviceGone(const QString& peerKey, const QString& deviceId) {
    if (peerKey.isEmpty() || session_->dmAccountId().isEmpty()) return;
    DmSessionStore::remove(session_->dmAccountId(), peerKey, deviceId);
    invalidateSessions(peerKey);
}

// --- Device lists ---

void DmSessionController::onDeviceFrame(Magic magic, const QJsonObject& obj) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || session_->dmMasterKey().isEmpty()) return;

    if (magic == Magic::DeviceListChanged) {
        const QString peerKey = obj.value("userId").toString();
        const auto version = dmwire::numberOf(obj.value("version"));
        if (!dmwire::isPeer(peerKey) || !version) return;

        // Started over: new identity keys, and every old device gone with them.
        if (*version == 0) {
            if (peerKey != ownUserId()) DmSessionStore::removeAll(account, peerKey);
            invalidateSessions(peerKey);
            return;
        }

        const auto held = DeviceList::cached(account, peerKey, session_->dmMasterKey());
        if (held && held->version >= *version) return;

        invalidateSessions(peerKey);
        if (!listWanted_.contains(peerKey)) {
            listWanted_.insert(peerKey);
            socketManager_->requestDeviceList(peerKey);
        }
        return;
    }

    if (magic != Magic::DeviceListFetchResponse) return;

    const QString peerKey = obj.value("userId").toString();
    if (!listWanted_.remove(peerKey)) return;
    if (obj.value("status").toString() != QLatin1String("success")) return;

    const std::optional<dmwire::ListAnswer> answer = dmwire::parseListAnswer(obj);
    if (!answer || !dmwire::listAnswerSigned(*answer, socketManager_->serverKeyOf(peerKey))) {
        qWarning() << "DM: a device list for" << peerKey << "did not verify; ignored";
        return;
    }

    // Signed by the identity key held for them: one's own, or the pinned one.
    const bool own = peerKey == ownUserId();
    QByteArray signKey = own ? session_->dmIdentity().signPublicKey : QByteArray();
    if (!own) {
        const auto peer = network::DmPeerIdentityStore::load(account, peerKey, session_->dmMasterKey());
        if (peer.isValid()) signKey = peer.signPublicKey;
    }
    if (signKey.isEmpty() || !answer->list.verify(signKey, socketManager_->serverKeyOf(peerKey), network::peer::userIdOf(peerKey))) {
        qWarning() << "DM: the device list of" << peerKey << "is not signed by the identity key held; ignored";
        return;
    }

    const DeviceList::Update update = keepList(peerKey, answer->list);
    if (update.status != DeviceList::Update::Status::Newer) return;

    // Said in the conversation, without names or a count: safety words stay.
    if (!own && dmconv::exists(account, peerKey, ownUserId()))
        emit peerDevicesChanged(peerKey, !update.added.isEmpty(), !update.removed.isEmpty());
}

// --- Incoming requests ---

void DmSessionController::onDmRequestReceived(const dmwire::Request& r) {
    if (session_->dmAccountId().isEmpty() || r.toDeviceId != session_->dmDeviceId()) return;

    PendingIncomingDmRequest pending;
    pending.fromDeviceId = r.fromDeviceId;
    pending.ephemeralPublicKey = r.ephemeralPublicKey;
    pending.spkKeyId = r.spkKeyId;
    pending.hasOpk = r.hasOpk;
    pending.opkKeyId = r.opkKeyId;
    pending.ephemeral = r.ephemeral;
    pending.device = r.device;
    pending.replaces = r.replaces;

    const QString fromUserId = r.fromUserId;
    const bool own = fromUserId == ownUserId();

    // A device session from a linked server's person only for a conversation held here; any other is a request,
    // held like one.
    if (r.device && network::peer::isRemote(fromUserId) && !dmconv::exists(session_->dmAccountId(), fromUserId, ownUserId())) {
        // ... except while this account's own request to them is out (another own device sent it) or the
        // home server closed the conversation here: then it is kept until their accept makes the conversation, and
        // completed then, as on a first acceptance. Never a Requests card (nor a hidden row) for it.
        const bool requestOut = outgoing_.requestOutstanding(fromUserId);
        const bool closed = gates_.closedFor(fromUserId);
        if (plexuspeople::deviceRequestStep(false, requestOut, closed) == plexuspeople::DeviceRequestStep::Park) {
            QList<dmwire::Request>& parked = devicesBeforeAccept_[fromUserId];
            if (parked.size() < 16) parked.append(r);
            while (devicesBeforeAccept_.size() > 64) devicesBeforeAccept_.erase(devicesBeforeAccept_.begin());
            qInfo() << "Plexus: a device session from" << fromUserId << "kept until the accept";
            return;
        }
        holdRemoteRequest(r);
        return;
    }

    // A silent device session: no question, completed on receipt, nothing sent back.
    if (r.device) {
        if (answeredRequests_.contains(r.ephemeralPublicKey)) return;

        // Listed, or about to be: one that is not is checked against the list once it comes.
        const auto list = DeviceList::cached(session_->dmAccountId(), fromUserId, session_->dmMasterKey());
        if (!list || !list->contains(r.fromDeviceId)) {
            unlistedSessions_[fromUserId].insert(r.fromDeviceId);
            if (!listWanted_.contains(fromUserId)) {
                listWanted_.insert(fromUserId);
                socketManager_->requestDeviceList(fromUserId);
            }
        }

        if (own) {
            completeRequest(fromUserId, pending, session_->dmIdentity().dhPublicKey, true);
            return;
        }

        // Someone else's: the identity pinned for them, or fetched first.
        const auto peer = network::DmPeerIdentityStore::load(session_->dmAccountId(), fromUserId, session_->dmMasterKey());
        if (!peer.isValid()) {
            QList<PendingIncomingDmRequest>& parked = parkedDeviceRequests_[fromUserId];
            if (parked.size() < 16) parked.append(pending);
            socketManager_->requestDmIdentity(fromUserId);
            return;
        }

        if (completeRequest(fromUserId, pending, peer.dhPublicKey, true)
            && !dmconv::exists(session_->dmAccountId(), fromUserId, ownUserId())) {
            // A conversation this device had not heard of (it linked since): it has one now.
            try {
                DmConversationState::store(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), {});
            } catch (const std::exception& e) {
                qWarning() << "DM: could not record the conversation with" << fromUserId << "-" << e.what();
            }
            emit conversationUpsertRequested(fromUserId, dmnames::shown(fromUserId, uiController_->getUsersTreeModel()), DmConversationsModel::SessionState::Active, false);
            trust_.refreshBadge(fromUserId);
        }
        return;
    }

    // A person's request comes from someone else only.
    if (own) return;

    // A conversation starts with its history saved, and is switched later
    // if both want that. A request for anything else is not one this
    // client makes, and is declined unasked.
    if (r.ephemeral) {
        qInfo() << "DM request from" << fromUserId << "asked to start without history; declined";
        socketManager_->sendDmRequestReject(fromUserId, r.fromDeviceId);
        return;
    }

    // From someone on a linked server: always held under Requests with its first message, never asked. From
    // someone here with a first message: a friend request, held and read the same way.
    if (network::peer::isRemote(fromUserId) || !r.first.isEmpty()) {
        holdRemoteRequest(r);
        return;
    }

    // The same request again (the server sends what was not acknowledged once
    // more, after a drop): the one already held or answered is not asked
    // about twice. Its frame is still held, if the first one is.
    if (const auto held = pendingIncomingDmRequests_.find(fromUserId);
        held != pendingIncomingDmRequests_.end() && held->ephemeralPublicKey == r.ephemeralPublicKey) {
        const quint64 again = socketManager_->mailbox().hold();
        if (again != 0) {
            socketManager_->mailbox().release(held->mailboxToken == again ? 0 : held->mailboxToken);
            held->mailboxToken = again;
        }
        qInfo() << "DM request from" << fromUserId << "came again while held; not asked twice";
        return;
    }
    if (answeredRequests_.contains(r.ephemeralPublicKey)) {
        qInfo() << "DM request from" << fromUserId << "came again after it was answered; dropped";
        return;
    }

    // One from the same person that this one replaces is dealt with: its frame is let go.
    finishRequest(fromUserId);

    // Not acknowledged to the server until it is answered: a request lost to a crash while it waits is lost for good.
    pending.mailboxToken = socketManager_->mailbox().hold();
    pendingIncomingDmRequests_[fromUserId] = pending;

    // Answered on another device of one's own already: that answer is this one's.
    const auto sibling = siblingAnswers_.constFind(fromUserId);
    if (sibling != siblingAnswers_.constEnd() && QDateTime::currentMSecsSinceEpoch() - sibling->atMs < kSiblingAnswerMs) {
        const bool accepted = sibling->accepted;
        siblingAnswers_.remove(fromUserId);
        onRequestAnsweredElsewhere(fromUserId, accepted);
        return;
    }

    // Asked a moment later: another device of one's own may have answered it,
    // and its word may be right behind this request.
    const QString accountId = session_->dmAccountId();
    const QByteArray key = r.ephemeralPublicKey;
    QPointer<DmSessionController> self(this);
    QTimer::singleShot(kAskDelayMs, this, [self, fromUserId, key, accountId] {
        if (!self) return;
        const auto held = self->pendingIncomingDmRequests_.constFind(fromUserId);
        if (held == self->pendingIncomingDmRequests_.constEnd() || held->ephemeralPublicKey != key || held->silent) return;
        self->askAboutRequest(fromUserId, key, accountId);
    });
}

void DmSessionController::onRequestAnsweredElsewhere(const QString& peerUserId, bool accepted) {
    if (peerUserId.isEmpty() || peerUserId == ownUserId()) return;

    // Held here until verified: another own device's answer stands for it too.
    if (network::FirstContactStore::instance().heldFrom(peerUserId)) {
        if (accepted) {
            acceptHeld(peerUserId);
            if (auto held = pendingIncomingDmRequests_.find(peerUserId); held != pendingIncomingDmRequests_.end()) held->silent = true;
        } else {
            network::FirstContactStore::instance().drop(peerUserId);
            afterDecline(peerUserId);
        }
        return;
    }

    const auto it = pendingIncomingDmRequests_.find(peerUserId);
    if (it == pendingIncomingDmRequests_.end()) {
        // The request is on its way, or this device never got one: kept for a while.
        siblingAnswers_.insert(peerUserId, { accepted, QDateTime::currentMSecsSinceEpoch() });
        while (siblingAnswers_.size() > 64) siblingAnswers_.erase(siblingAnswers_.begin());
        return;
    }

    if (!accepted) {
        qInfo() << "DM request from" << peerUserId << "was declined on another device";
        finishRequest(peerUserId);
        prompts_->withdrawDmRequestQuestion(dmnames::shown(peerUserId, uiController_->getUsersTreeModel()));
        return;
    }

    // Accepted there: completed here too, once the person's identity is checked; nothing is sent to them.
    it->silent = true;
    it->accepted = true;
    socketManager_->requestDmIdentity(peerUserId);

    // The question still up here has its answer: it goes, and its no is not sent (see askAboutRequest).
    prompts_->withdrawDmRequestQuestion(dmnames::shown(peerUserId, uiController_->getUsersTreeModel()));
}

void DmSessionController::askAboutRequest(const QString& fromUserId, const QByteArray& ephemeralPublicKey,
                                          const QString& accountId)
{
    // Answered later than asked: the answer is for this request, on this
    // account, or for nothing. The login may have ended meanwhile, or a
    // newer request from the same person taken this one's place; that one
    // has its own question.
    auto stillPending = [&]() {
        const auto still = pendingIncomingDmRequests_.constFind(fromUserId);
        if (session_->dmAccountId() == accountId && still != pendingIncomingDmRequests_.constEnd()
            && still->ephemeralPublicKey == ephemeralPublicKey) return true;
        qInfo() << "DM request from" << fromUserId << "answered after it was gone; dropped";
        return false;
    };

    // Held while the lock is up, and asked when it closes. Still pending then
    // is checked above, so a login that ended meanwhile asks nothing.
    auto waitForUnlock = [&]() {
        if (!stillPending()) return;
        pendingIncomingDmRequests_[fromUserId].waitingForUnlock = true;

        QPointer<DmSessionController> self(this);
        AppLockController::whenUnlocked(this, [self, fromUserId, ephemeralPublicKey, accountId] {
            if (!self) return;
            const auto held = self->pendingIncomingDmRequests_.constFind(fromUserId);
            if (held == self->pendingIncomingDmRequests_.constEnd() || !held->waitingForUnlock
                || held->ephemeralPublicKey != ephemeralPublicKey) return;
            self->pendingIncomingDmRequests_[fromUserId].waitingForUnlock = false;
            self->askAboutRequest(fromUserId, ephemeralPublicKey, accountId);
        });
    };

    // A friend's new conversation is accepted unasked, past the gate: friends land in DMs, never in Requests.
    // One that would replace a conversation held is still asked about below.
    if (isFriend(fromUserId) && !dmconv::exists(accountId, fromUserId, ownUserId())) {
        if (!stillPending()) return;
        qInfo() << "DM request from" << fromUserId << "(a friend) accepted unasked";
        pendingIncomingDmRequests_[fromUserId].accepted = true;
        socketManager_->requestDmIdentity(fromUserId);
        return;
    }

    // "Only accept direct messages from verified contacts": a new request from someone not
    // verified waits under Requests instead of being asked about. Conversations held already are not new.
    if (!dmconv::exists(accountId, fromUserId, ownUserId())) {
        const auto pinned = network::DmPeerIdentityStore::load(accountId, fromUserId, session_->dmMasterKey());
        const auto gate = network::contact::gateRequest(network::FirstContactStore::instance().verifiedOnly(),
                                                       pinned.isValid() && pinned.verified);
        if (gate == network::contact::RequestGate::Hold) {
            if (stillPending()) holdRequest(fromUserId);
            return;
        }
    }

    if (AppLockController::isLocked()) {
        qInfo() << "DM request from" << fromUserId << "held until the app lock is closed";
        waitForUnlock();
        return;
    }

    QString displayName = dmnames::onServer(fromUserId, uiController_->getUsersTreeModel());

    // One conversation per person. Accepting a request while one is live
    // replaces it, and the server can send one in that person's name: so
    // it is asked about first, plainly, with No as the answer unless the
    // user says otherwise.
    if (dmconv::exists(accountId, fromUserId, ownUserId())) {
        const bool replace = prompts_->confirm(
            QCoreApplication::translate("DmSessionController", "messageBox.dmRequestReplacesSession.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.dmRequestReplacesSession.body").arg(displayName));

        // Closed by the lock coming up, not answered.
        if (AppLockController::isLocked()) {
            waitForUnlock();
            return;
        }

        if (!stillPending()) return;
        if (!replace) return rejectRequest(fromUserId);
    }

    const bool accepted = prompts_->askAcceptDmRequest(displayName);
    if (AppLockController::isLocked()) {
        waitForUnlock();
        return;
    }

    if (!stillPending()) return;

    // Accepted on another device while asked here: that answer stands, and the question was withdrawn.
    if (pendingIncomingDmRequests_.value(fromUserId).silent) return;

    if (accepted) {
        // Only now is an identity answer for this person one that was asked for.
        pendingIncomingDmRequests_[fromUserId].accepted = true;
        socketManager_->requestDmIdentity(fromUserId);
    } else {
        rejectRequest(fromUserId);
    }
}

bool DmSessionController::completeRequest(const QString& peerKey, const PendingIncomingDmRequest& p,
                                          const QByteArray& dhPublicKey, bool answerKeys) {
    // Made with a key this device no longer holds: it can never be answered.
    // Said so, to its sender, rather than left waiting; the server gets this
    // device's keys in place of the old ones, so asking again works.
    const auto unanswerable = [&] {
        keyStore_->republishPrekeys();
        if (answerKeys) socketManager_->sendDmRequestReject(peerKey, p.fromDeviceId, QStringLiteral("KEYS"));
    };

    const QByteArray spkPriv = keyStore_->signedPrekeyPrivateKey(p.spkKeyId);
    if (spkPriv.isEmpty()) {
        qWarning() << "DM request from" << peerKey << "references unknown SPK id" << p.spkKeyId;
        unanswerable();
        return false;
    }

    // A request answered once is not answered again: without a one-time
    // prekey it could be replayed word for word, and would be read again.
    if (!keyStore_->claimHandshake(p.spkKeyId, p.ephemeralPublicKey)) {
        qWarning() << "DM request from" << peerKey << "repeats one already answered; refused";
        return false;
    }
    rememberAnswered(p.ephemeralPublicKey);

    QByteArray opkPriv;
    if (p.hasOpk) {
        opkPriv = keyStore_->oneTimePrekeyPrivateKey(p.opkKeyId);
        if (opkPriv.isEmpty()) {
            qWarning() << "DM request from" << peerKey << "references unknown/consumed OPK id" << p.opkKeyId;
            unanswerable();
            return false;
        }
    }

    try {
        // The mode and both devices are bound into the key: if the request
        // was relayed with others than it was sent with, nothing will ever decrypt.
        QByteArray sessionKey = DmHandshakeService::completeAsResponder(
            session_->dmIdentity().dhPrivateKey, spkPriv, opkPriv, dhPublicKey, p.ephemeralPublicKey, p.ephemeral,
            p.fromDeviceId, session_->dmDeviceId());

        // Our signed prekey pair is our first ratchet key pair - it is what the
        // initiator addressed its opening message to.
        const crypto::DmRatchet::State responder = crypto::DmRatchet::responder(sessionKey, spkPriv);
        sodium_memzero(sessionKey.data(), static_cast<size_t>(sessionKey.size()));

        // Both devices set up a session with each other at once: neither overwrites what the other
        // already sealed under. The tie-break keeps one session active on both sides, the other
        // one receive-only (DmSessionStore::collide()). Only for a first setup: a request that
        // replaces a session its sender dropped, or a person's request, takes the place of what is held.
        const QString account = session_->dmAccountId();
        DmSessionStore::Session held;
        if (p.device && !p.replaces && DmSessionStore::exists(account, peerKey, p.fromDeviceId)) {
            try {
                held = DmSessionStore::load(account, peerKey, p.fromDeviceId, session_->dmMasterKey());
            } catch (const std::exception& e) {
                qWarning() << "DM: the session held with a device of" << peerKey << "does not open:" << e.what();
            }
        }
        const bool keep = DmSessionStore::keepsInitiator(ownUserId(), session_->dmDeviceId(), peerKey, p.fromDeviceId);
        if (DmSessionStore::crosses(held.ratchet, p.device, p.replaces))
            qInfo() << "DM: a session with a device of" << peerKey << "was set up from both sides at once;"
                    << (keep ? "keeping this side's" : "taking the other side's");
        const DmSessionStore::Session stored = DmSessionStore::afterRequest(held, responder, p.device, p.replaces, keep);
        DmSessionStore::store(account, peerKey, p.fromDeviceId, session_->dmMasterKey(), stored);

        // A setup of this device's own toward that one, still to be sent, is not needed now.
        replacing_.remove(peerKey + QLatin1Char('/') + p.fromDeviceId);

        if (p.hasOpk) keyStore_->consumeOneTimePrekey(p.opkKeyId);
        return true;
    } catch (const std::exception& e) {
        qWarning() << "Failed to complete a DM request from" << peerKey << ":" << e.what();
        return false;
    }
}

void DmSessionController::completeParked(const QString& peerKey, const QByteArray& dhPublicKey) {
    const QList<PendingIncomingDmRequest> parked = parkedDeviceRequests_.take(peerKey);
    bool any = false;
    for (const PendingIncomingDmRequest& p : parked) any = completeRequest(peerKey, p, dhPublicKey, true) || any;
    if (!any || dmconv::exists(session_->dmAccountId(), peerKey, ownUserId())) return;

    try {
        DmConversationState::store(session_->dmAccountId(), peerKey, session_->dmMasterKey(), {});
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the conversation with" << peerKey << "-" << e.what();
    }
    emit conversationUpsertRequested(peerKey, dmnames::shown(peerKey, uiController_->getUsersTreeModel()), DmConversationsModel::SessionState::Active, false);
    trust_.refreshBadge(peerKey);
}

void DmSessionController::onDmIdentityReceived(
    const QString& peerKey, const QByteArray& dhPublicKey,
    const QByteArray& signPublicKey, qint64 timestampMs, const QByteArray& serverSignature, const QJsonObject& log)
{
    // Only for a request the user accepted (here or on another own device),
    // or silent device requests parked for it: while the question is still up
    // an answer is the server's own doing, and would settle a conversation
    // nobody agreed to.
    const auto asked = pendingIncomingDmRequests_.constFind(peerKey);
    const bool forRequest = asked != pendingIncomingDmRequests_.constEnd() && asked->accepted;
    const bool forParked = parkedDeviceRequests_.contains(peerKey);
    const bool forCheck = trust_.wanted_.remove(peerKey);
    const bool forPreview = previewWanted_.remove(peerKey);
    if (!forRequest && !forParked && !forCheck && !forPreview) {
        qWarning() << "Ignoring an identity answer for" << peerKey << "that was not asked for";
        return;
    }

    // Signed by their server, under the userId it knows them by.
    QByteArray serverKey = socketManager_->serverKeyOf(peerKey);
    const QString rawUserId = network::peer::userIdOf(peerKey);
    const QByteArray payload = synapsys::network::dmIdentityTranscript(rawUserId.toUtf8(), dhPublicKey, signPublicKey, timestampMs);
    const bool signedByServer = serverKey.size() == crypto_sign_PUBLICKEYBYTES && serverSignature.size() == crypto_sign_BYTES
        && crypto_sign_verify_detached(
            reinterpret_cast<const unsigned char*>(serverSignature.constData()),
            reinterpret_cast<const unsigned char*>(payload.constData()), payload.size(),
            reinterpret_cast<const unsigned char*>(serverKey.constData())) == 0
        // And in the key log under a head the server signed: without it, as good as a bad signature.
        && network::keylog::verifyIdentity(log, rawUserId, dhPublicKey, signPublicKey, serverKey).has_value();

    // A first-contact check: the keys go to it as fetched, signed; it decides against the link or the words.
    if (forCheck) {
        if (signedByServer) emit trust_.identityFetched(peerKey, dhPublicKey, signPublicKey);
        else emit trust_.identityFetchFailed(peerKey);
        if (!forRequest && !forParked && !forPreview) return;
    }

    // A held request's preview: opened with the keys as their server proved them, nothing pinned yet.
    if (forPreview && signedByServer) previewHeld(peerKey, dhPublicKey);
    else if (forPreview) settleHidden(peerKey, false);
    if (!forRequest && !forParked) return;

    if (!signedByServer) {
        qWarning() << "Server signature or key log proof invalid on identity response for" << peerKey;
        if (forRequest) {
            heldAcceptFailed(peerKey);
            finishRequest(peerKey);
        }
        parkedDeviceRequests_.remove(peerKey);
        return;
    }

    // The request this identity is for; trusting it can wait on the user.
    const QByteArray requestKey = pendingIncomingDmRequests_.value(peerKey).ephemeralPublicKey;
    if (!trust_.trustIdentity(peerKey, dhPublicKey, signPublicKey)) {
        // Only if it is still the one this was for.
        if (forRequest && pendingIncomingDmRequests_.value(peerKey).ephemeralPublicKey == requestKey) {
            heldAcceptFailed(peerKey);
            finishRequest(peerKey);
        }
        parkedDeviceRequests_.remove(peerKey);
        return;
    }

    if (forParked) completeParked(peerKey, dhPublicKey);
    if (!forRequest) return;

    // Gone, or replaced by a newer one, while the question was up.
    if (!pendingIncomingDmRequests_.contains(peerKey)
        || pendingIncomingDmRequests_.value(peerKey).ephemeralPublicKey != requestKey) {
        qInfo() << "DM request from" << peerKey << "changed while its identity was being checked; dropped";
        return;
    }

    PendingIncomingDmRequest p = pendingIncomingDmRequests_.take(peerKey);

    // Answered from here on, whichever way it goes: its frame may be acknowledged.
    rememberAnswered(p.ephemeralPublicKey);
    const QScopeGuard letGo([this, token = p.mailboxToken] { socketManager_->mailbox().release(token); });

    // A new conversation in place of one there was: the old one's sessions go.
    if (!p.silent) DmSessionStore::removeAll(session_->dmAccountId(), peerKey);

    if (!completeRequest(peerKey, p, dhPublicKey, !p.silent)) {
        if (p.fromHeld) {
            network::FirstContactStore::instance().setAcceptFailed(peerKey, true);
            emit conversationSessionStateChanged(peerKey, DmConversationsModel::SessionState::Held);
        }
        if (!p.silent && keyStore_->signedPrekeyPrivateKey(p.spkKeyId).isEmpty())
            prompts_->warn(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestUnanswerable.title"),
                QCoreApplication::translate("DmSessionController", "messageBox.dmRequestUnanswerable.body").arg(dmnames::shown(peerKey, uiController_->getUsersTreeModel())));
        return;
    }

    // A held request is let go only now that its session is made.
    if (p.fromHeld) network::FirstContactStore::instance().drop(peerKey);

    // In the mode asked for, from the first message, both directions.
    try {
        if (!DmConversationState::exists(session_->dmAccountId(), peerKey) || !p.silent)
            DmConversationState::store(session_->dmAccountId(), peerKey, session_->dmMasterKey(),
                                       DmConversationState::State::withHistory(!p.ephemeral));
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the agreement with" << peerKey << "-" << e.what();
    }

    // A request of ours to them that crossed theirs: this agreement answers it too (a friend request's stays).
    if (outgoing_.outgoingRequestHere(peerKey) && !outgoing_.quietRequestTo(peerKey)) {
        outgoing_.pending_.remove(peerKey);
        DmSessionStore::removePendingFirst(session_->dmAccountId(), peerKey);
    }

    QString displayName = dmnames::shown(peerKey, uiController_->getUsersTreeModel());
    emit conversationUpsertRequested(peerKey, displayName, DmConversationsModel::SessionState::Active, p.ephemeral);
    // A held request's row is there already, and an upsert leaves a row as it is: a conversation now.
    emit conversationSessionStateChanged(peerKey, DmConversationsModel::SessionState::Active);
    trust_.refreshBadge(peerKey);
    emit dmSessionEstablished(peerKey, p.ephemeral);

    // The device that asked hears it from this one; one's other devices are told, and complete theirs silently.
    if (!p.silent) {
        socketManager_->sendDmRequestAccept(peerKey, p.fromDeviceId);
        if (acceptsSent_.size() >= 64 && !acceptsSent_.contains(peerKey)) acceptsSent_.erase(acceptsSent_.begin());
        acceptsSent_.insert(peerKey, QDateTime::currentMSecsSinceEpoch());
        if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(peerKey, true));
    }

    // From a linked server: the first message it carried is read now, through the session just made.
    if (!p.first.isEmpty()) {
        dmwire::Request carried;
        carried.fromUserId = peerKey;
        carried.fromDeviceId = p.fromDeviceId;
        carried.toDeviceId = session_->dmDeviceId();
        carried.first = p.first;
        if (const std::optional<dmwire::Incoming> first = dmwire::firstOf(carried)) emit firstMessageAccepted(*first);
    }

    qInfo() << "DM session established (responder) with" << peerKey << (p.silent ? "- answered on another device" : "");
}

void DmSessionController::finishRequest(const QString& peerKey) {
    const auto it = pendingIncomingDmRequests_.find(peerKey);
    if (it == pendingIncomingDmRequests_.end()) return;

    const quint64 token = it->mailboxToken;
    rememberAnswered(it->ephemeralPublicKey);
    pendingIncomingDmRequests_.erase(it);
    socketManager_->mailbox().release(token);
}

crypto::DmAddress DmSessionController::here(const QString& peerKey) const {
    // Where the person is: their server's key and their id there, for someone here or on a linked server.
    return addressOf(peerKey);
}

crypto::DmAddress DmSessionController::addressOf(const QString& peerKey) const {
    return { socketManager_->serverKeyOf(peerKey), network::peer::userIdOf(peerKey) };
}

crypto::DmAddress DmSessionController::self() const {
    return here(ownUserId());
}

void DmSessionController::rememberAnswered(const QByteArray& ephemeralPublicKey) {
    // Bounded; the oldest is forgotten, and a request that old does not come again.
    constexpr int kRemembered = 256;
    if (answeredRequests_.contains(ephemeralPublicKey)) return;

    answeredRequests_.insert(ephemeralPublicKey);
    answeredOrder_.append(ephemeralPublicKey);
    while (answeredOrder_.size() > kRemembered) answeredRequests_.remove(answeredOrder_.takeFirst());
}

void DmSessionController::onDmIdentityFailed(const QString& peerKey, const QString& error) {
    qWarning() << "DM identity fetch failed for" << peerKey << ":" << error;
    if (trust_.wanted_.remove(peerKey)) emit trust_.identityFetchFailed(peerKey);
    if (previewWanted_.remove(peerKey)) settleHidden(peerKey, false);
    heldAcceptFailed(peerKey);
    finishRequest(peerKey);
    parkedDeviceRequests_.remove(peerKey);
}

void DmSessionController::takeParkedDevices(const QString& peer) {
    // Their device sessions kept until now: completed as any device session of a conversation here.
    const QList<dmwire::Request> parked = devicesBeforeAccept_.take(peer);
    for (const dmwire::Request& r : parked) onDmRequestReceived(r);
}

void DmSessionController::onDmSessionEndNoticed(const QString& fromUserId) {
    // The server's word alone ends no conversation: the peer says so inside it, and that is what removes the session.
    // If that marker never comes, the session lingers until the peer starts a new one. A request of theirs with no
    // conversation goes at once, silently: held under Requests, or being asked about.
    auto& store = network::FirstContactStore::instance();
    const bool held = store.heldFrom(fromUserId).has_value();
    const bool asking = pendingIncomingDmRequests_.contains(fromUserId);
    switch (plexusui::endFromPeer(dmconv::exists(session_->dmAccountId(), fromUserId, ownUserId()), held || asking)) {
        case plexusui::EndHere::Conversation:
            qInfo() << "Server reports the DM session with" << fromUserId << "ended; waiting for the peer's own word";
            return;
        case plexusui::EndHere::DropRequest:
            if (held) store.drop(fromUserId);
            // A request being asked about: answered (its frame let go, its key remembered), so a yes later does nothing.
            if (asking) {
                const PendingIncomingDmRequest p = pendingIncomingDmRequests_.take(fromUserId);
                rememberAnswered(p.ephemeralPublicKey);
                socketManager_->mailbox().release(p.mailboxToken);

                // Its question, if it is up, goes too: nothing is left to answer.
                prompts_->withdrawDmRequestQuestion(dmnames::shown(fromUserId, uiController_->getUsersTreeModel()));
            }
            hiddenHeld_.remove(fromUserId);
            emit conversationRemoved(fromUserId);
            emit heldRequestGone(fromUserId);
            return;
        case plexusui::EndHere::Nothing:
            return;
    }
}

void DmSessionController::onRequestGone(const QString& peerUserId) {
    const qint64 sent = acceptsSent_.take(peerUserId);
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || !plexusui::dropOnNoRequest(sent, QDateTime::currentMSecsSinceEpoch())) {
        qInfo() << "DM: an accept of" << peerUserId << "found no request; nothing in flight here";
        return;
    }

    // The conversation the accept made, the first message it read and the request held: all go, without a word.
    network::FirstContactStore::instance().drop(peerUserId);
    pendingIncomingDmRequests_.remove(peerUserId);
    dmconv::forget(account, peerUserId);
    network::DmHistoryStore::remove(account, peerUserId);
    session_->clearEphemeralMessages(peerUserId);
    qInfo() << "DM: the request of" << peerUserId << "was gone when it was accepted; dropped";
    emit conversationRemoved(peerUserId);
}

void DmSessionController::rejectRequest(const QString& fromUserId) {
    const QString device = pendingIncomingDmRequests_.value(fromUserId).fromDeviceId;
    finishRequest(fromUserId);
    socketManager_->sendDmRequestReject(fromUserId, device);
    if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(fromUserId, false));
}

void DmSessionController::closeByServer(const QString& peerUserId) {
    if (!network::peer::isRemote(peerUserId) || network::peer::isUnanswered(peerUserId)) return;
    const QString account = session_->dmAccountId();
    if (account.isEmpty()) return;

    // A request of theirs held here goes without a word: their server knows already, and nothing would reach them.
    auto& firstContact = network::FirstContactStore::instance();
    const bool held = firstContact.heldFrom(peerUserId).has_value();
    if (held) firstContact.drop(peerUserId);

    // A request of ours still out to them.
    outgoing_.pending_.remove(peerUserId);
    pendingIncomingDmRequests_.remove(peerUserId);

    // The conversation: every device session and the agreement. Its row stays while this runs, closed.
    const bool existed = dmconv::exists(account, peerUserId, ownUserId());
    if (existed) dmconv::forget(account, peerUserId);
    if (held && !existed) emit conversationRemoved(peerUserId);
    qInfo() << "Plexus: the home server closed the conversation with" << peerUserId;
}

void DmSessionController::onDmSessionEndedByPeer(const QString& fromUserId) {
    if (!dmconv::exists(session_->dmAccountId(), fromUserId, ownUserId())) return;

    dmconv::forget(session_->dmAccountId(), fromUserId);
    emit conversationRemoved(fromUserId);

    QString displayName = dmnames::shown(fromUserId, uiController_->getUsersTreeModel());
    prompts_->info(
        QCoreApplication::translate("DmSessionController", "messageBox.dmSessionEnded.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.dmSessionEnded.body").arg(displayName)
    );
}

void DmSessionController::onDmSessionEndedByOwnDevice(const QString& peerUserId) {
    if (!dmconv::exists(session_->dmAccountId(), peerUserId, ownUserId())) return;

    // Ended on another device of one's own: ended here too, without a question.
    dmconv::forget(session_->dmAccountId(), peerUserId);
    emit conversationRemoved(peerUserId);
}

void DmSessionController::endDmSession(const QString& peerUserId) {
    if (peerUserId.isEmpty()) return;

    // Said to the peer inside the conversation first, while the ratchets are
    // still here to say it with; then the server is told to stop relaying.
    if (endMarkerSender_) endMarkerSender_(peerUserId);
    dmconv::forget(session_->dmAccountId(), peerUserId);
    socketManager_->sendDmSessionEnd(peerUserId);
    emit conversationRemoved(peerUserId);
}

void DmSessionController::setEndMarkerSender(std::function<bool(const QString&)> sender) {
    endMarkerSender_ = std::move(sender);
}

void DmSessionController::setOwnControlSender(std::function<bool(const QString&)> sender) {
    ownControlSender_ = std::move(sender);
}

void DmSessionController::clearPendingRequests() {
    outgoing_.pending_.clear();
    pendingIncomingDmRequests_.clear();
    parkedDeviceRequests_.clear();
    devicesBeforeAccept_.clear();
    trust_.wanted_.clear();
    lookup_.typed_.clear();
    lookup_.links_.clear();
    lookup_.linkBundles_.clear();
    acceptsSent_.clear();
    previewWanted_.clear();
    siblingAnswers_.clear();
    bundleWanted_.clear();
    stale_.clear();
    handledAt_.clear();
    listWanted_.clear();
    unlistedSessions_.clear();
}

// --- Linked servers (Plexus) ---

void DmSessionController::holdRemoteRequest(const dmwire::Request& r) {
    auto& store = network::FirstContactStore::instance();
    const QString from = r.fromUserId;

    // The same request again (sent again after a drop, or to this device once more): held already.
    if (const auto held = store.heldFrom(from); held && held->ephemeralPublicKey == r.ephemeralPublicKey) return;
    if (answeredRequests_.contains(r.ephemeralPublicKey)) return;

    network::FirstContactStore::HeldRequest held;
    held.fromUserId = from;
    held.fromDeviceId = r.fromDeviceId;
    held.ephemeralPublicKey = r.ephemeralPublicKey;
    held.spkKeyId = r.spkKeyId;
    held.hasOpk = r.hasOpk;
    held.opkKeyId = r.opkKeyId;
    held.receivedMs = QDateTime::currentMSecsSinceEpoch();
    held.ephemeral = r.ephemeral;
    held.first = dmwire::keptFirst(r);

    // Too large to keep: the request is held all the same, its row saying so.
    if (!held.first.isEmpty()
        && QJsonDocument(held.first).toJson(QJsonDocument::Compact).size() > network::FirstContactStore::kMaxFirstBytes) {
        held.first = QJsonObject();
        held.firstTooLarge = true;
    }
    store.hold(held);

    // A new request replaced the old one and its preview: asked again, unless an answer is still on its way.
    if (!previewWanted_.contains(from)) previewAsked_.remove(from);

    // A friend's new conversation: accepted unasked, its first message read once the session is made.
    const bool local = !network::peer::isRemote(from);
    if (isFriend(from) && !dmconv::exists(session_->dmAccountId(), from, ownUserId())) {
        qInfo() << "DM request from" << from << "(a friend) accepted unasked";
        acceptHeld(from);
        return;
    }

    // Shown under Requests at once, unless it may be a friend request (it carries a first message that can be read
    // before accepting) or "Only friends" holds: then its preview decides (settleHidden()).
    const bool readable = !held.first.isEmpty() && !held.hasOpk;
    const bool hidden = (local && !held.first.isEmpty()) || readable || (!local && gates_.onlyFriendsHolds());
    if (hidden) {
        hiddenHeld_.insert(from);
        while (hiddenHeld_.size() > 2 * network::FirstContactStore::kMaxHeld) hiddenHeld_.erase(hiddenHeld_.begin());
        qInfo() << "DM request from" << from << "held until its first message is read";

        // Nothing to read (too large to keep, or none): settled now.
        if (held.first.isEmpty()) {
            settleHidden(from, false);
            return;
        }
    } else {
        qInfo() << "DM request from" << from << "(a linked server) held under Requests";
        emit conversationUpsertRequested(from, dmnames::shown(from, uiController_->getUsersTreeModel()), DmConversationsModel::SessionState::Held, held.ephemeral);
        // A row kept from before (their server forgot the conversation or closed it, and they wrote again) is held too,
        // so the request shows under Requests and can be accepted; the upsert leaves an existing row's state as it was.
        emit conversationSessionStateChanged(from, DmConversationsModel::SessionState::Held);
        emit requestHeld(from);
    }

    // Answered on another device of one's own already: that answer is this one's.
    const auto sibling = siblingAnswers_.constFind(from);
    if (sibling != siblingAnswers_.constEnd() && QDateTime::currentMSecsSinceEpoch() - sibling->atMs < kSiblingAnswerMs) {
        const bool accepted = sibling->accepted;
        siblingAnswers_.remove(from);
        onRequestAnsweredElsewhere(from, accepted);
        return;
    }

    // The preview: the sender's identity from their server, then the first message opened without pinning anything.
    retryPreviews();
}

void DmSessionController::retryPreviews() {
    if (session_->dmAccountId().isEmpty()) return;

    // Once per row per connection: a lost answer is asked again on the next one.
    for (const auto& held : network::FirstContactStore::instance().held()) {
        const QString from = held.fromUserId;
        if (held.first.isEmpty() || !held.preview.isEmpty()) continue;

        // One that cannot be opened before it is accepted (a one-time prekey) is what it is: settled now.
        if (held.hasOpk) {
            settleHidden(from, false);
            continue;
        }
        if (previewAsked_.contains(from) || previewWanted_.size() >= 64) continue;
        previewAsked_.insert(from);
        previewWanted_.insert(from);
        socketManager_->requestDmIdentity(from);
    }
}

void DmSessionController::heldAcceptFailed(const QString& peerKey) {
    const auto it = pendingIncomingDmRequests_.constFind(peerKey);
    if (it == pendingIncomingDmRequests_.constEnd() || !it->fromHeld) return;

    // Still held, first message and all: its row says so, and Accept tries again.
    network::FirstContactStore::instance().setAcceptFailed(peerKey, true);
    emit conversationSessionStateChanged(peerKey, DmConversationsModel::SessionState::Held);
}

void DmSessionController::previewHeld(const QString& peerKey, const QByteArray& dhPublicKey) {
    const auto held = network::FirstContactStore::instance().heldFrom(peerKey);
    if (!held || held->first.isEmpty() || !held->preview.isEmpty()) return;

    // Made with a one-time prekey (strangers get none): not opened here, since that key is spent only on accepting.
    const QByteArray spkPriv = keyStore_->signedPrekeyPrivateKey(held->spkKeyId);
    if (spkPriv.isEmpty() || held->hasOpk) {
        settleHidden(peerKey, false);
        return;
    }

    dmwire::Request carried;
    carried.fromUserId = peerKey;
    carried.fromDeviceId = held->fromDeviceId;
    carried.toDeviceId = session_->dmDeviceId();
    carried.first = held->first;
    const std::optional<dmwire::Incoming> in = dmwire::firstOf(carried);
    if (!in) {
        settleHidden(peerKey, false);
        return;
    }

    QString plaintext;
    try {
        // The responder's side of the handshake, in memory only: nothing is claimed, stored or pinned.
        QByteArray sessionKey = DmHandshakeService::completeAsResponder(
            session_->dmIdentity().dhPrivateKey, spkPriv, QByteArray(), dhPublicKey, held->ephemeralPublicKey, held->ephemeral,
            held->fromDeviceId, session_->dmDeviceId());
        DmSessionStore::Session preview;
        preview.ratchet = crypto::DmRatchet::responder(sessionKey, spkPriv);
        sodium_memzero(sessionKey.data(), static_cast<size_t>(sessionKey.size()));

        crypto::DmAddress from = here(peerKey);
        from.deviceId = held->fromDeviceId;
        crypto::DmAddress to = self();
        to.deviceId = session_->dmDeviceId();
        const auto open = [&](const QByteArray& messageKey) {
            try {
                QByteArray bodyKey = crypto::DmMessageCrypto::openKey(messageKey, in->key, from, to, in->timestampMs, in->header, in->body);
                plaintext = crypto::DmMessageCrypto::openBody(bodyKey, in->body, here(peerKey), self(), in->timestampMs);
                sodium_memzero(bodyKey.data(), static_cast<size_t>(bodyKey.size()));
                return true;
            } catch (const std::exception&) {
                return false;
            }
        };
        if (DmSessionStore::receive(preview, in->header, open, QDateTime::currentMSecsSinceEpoch()) == DmSessionStore::Opened::None)
            throw std::runtime_error("the first message does not open");
    } catch (const std::exception& e) {
        qWarning() << "DM: the first message of a request from" << peerKey << "could not be previewed:" << e.what();
        settleHidden(peerKey, false);
        return;
    }

    // Its text only: a marker (which nobody types) shows nothing. A friend request goes under Friends. Someone here
    // gets no preview: their first message is a friend request or nothing (settleHidden() drops any other).
    std::optional<utils::DmEnvelope::Opened> opened = utils::DmEnvelope::open(plaintext);
    sodium_memzero(plaintext.data(), static_cast<size_t>(plaintext.size()) * sizeof(QChar));
    const bool friendRequest = opened && [&] {
        bool accept = true;
        return utils::DmControl::parseFriend(opened->body, accept) && !accept;
    }();
    if (!opened || utils::DmControl::isMarker(opened->body) || !network::peer::isRemote(peerKey)) {
        if (opened) sodium_memzero(opened->body.data(), static_cast<size_t>(opened->body.size()) * sizeof(QChar));

        // Someone here: a first message that opened and is no friend request is not kept (no preview,
        // nothing read on accepting); the request stays an ordinary held one. One that could not be opened is kept, as
        // it may still be one.
        if (opened && !friendRequest && !network::peer::isRemote(peerKey)) {
            network::FirstContactStore::HeldRequest plain = *held;
            plain.first = QJsonObject();
            plain.preview.clear();
            plain.firstTooLarge = false;
            network::FirstContactStore::instance().hold(plain);
        }
        settleHidden(peerKey, friendRequest);
        return;
    }

    // Links and pictures stay hidden until it is accepted (board PlexusRequest): plain text, pictures as a word.
    const QString shown = dmwire::previewText(opened->body,
                                              QCoreApplication::translate("DmSessionController", "label.previewPicture"),
                                              QCoreApplication::translate("DmSessionController", "label.previewFile"),
                                              network::FirstContactStore::kMaxPreviewChars);
    network::FirstContactStore::instance().setPreview(peerKey, shown);
    emit heldPreviewChanged(peerKey, shown);
    sodium_memzero(opened->body.data(), static_cast<size_t>(opened->body.size()) * sizeof(QChar));
    settleHidden(peerKey, false);
}

void DmSessionController::settleHidden(const QString& peerKey, bool friendRequest) {
    auto& store = network::FirstContactStore::instance();
    const std::optional<network::FirstContactStore::HeldRequest> held = store.heldFrom(peerKey);
    if (!held) {
        hiddenHeld_.remove(peerKey);
        return;
    }
    const bool wasHidden = hiddenHeld_.remove(peerKey);
    const bool talking = dmconv::exists(session_->dmAccountId(), peerKey, ownUserId());

    // A friend request: under Friends › Pending, never under Requests; a row shown for it goes (or, for a
    // conversation kept from before, is Active again).
    if (friendRequest) {
        if (!wasHidden) {
            if (talking) emit conversationSessionStateChanged(peerKey, DmConversationsModel::SessionState::Active);
            else emit conversationRemoved(peerKey);
        }
        emit friendRequestHeld(peerKey, held->receivedMs);
        return;
    }

    // "Only friends": anything else from a linked server goes without a word (declined from there is silent).
    if (network::peer::isRemote(peerKey) && gates_.onlyFriendsHolds() && !isFriend(peerKey)) {
        qInfo() << "DM request from" << peerKey << "dropped: only friends' requests come through";
        declineHeld(peerKey);
        return;
    }

    // Anything else held unseen is shown under Requests now, as it would have been at once.
    if (!wasHidden) return;
    emit conversationUpsertRequested(peerKey, dmnames::shown(peerKey, uiController_->getUsersTreeModel()), DmConversationsModel::SessionState::Held, held->ephemeral);
    emit conversationSessionStateChanged(peerKey, DmConversationsModel::SessionState::Held);
    emit requestHeld(peerKey);
}

// --- Friends -------------------------------------------------------------------------------------------

bool DmSessionController::holdsRequestFrom(const QString& peerKey) {
    return network::FirstContactStore::instance().heldFrom(peerKey).has_value();
}

void DmSessionController::dropHeldQuietly(const QString& peerKey) {
    auto& store = network::FirstContactStore::instance();
    if (!store.heldFrom(peerKey)) return;

    // Nothing to the sender, from here or the server (Ignore); one's other devices drop theirs too.
    store.drop(peerKey);
    hiddenHeld_.remove(peerKey);
    if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(peerKey, false));
    afterDecline(peerKey);
}

} // namespace synapsys::controller
