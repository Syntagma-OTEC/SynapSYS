#include "DmSessionController.h"

#include <algorithm>

#include <QDebug>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QDateTime>
#include <QStandardItem>
#include <QTimer>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/network/SecureProtocol.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/network/SocketManager.h"
#include "src/network/DmHandshakeService.h"
#include "src/network/DmPeerIdentityStore.h"
#include "src/network/LocalVault.h"
#include "src/ui/components/dialogs/SafetyNumberDialog.h"
#include "src/ui/pages/Overlay.h"
#include "src/network/DmHistoryStore.h"
#include "src/network/DmSessionStore.h"
#include "src/network/DmConversationState.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/controllers/dm/PlexusUi.h"
#include "src/network/DeviceList.h"
#include "src/network/ContactLink.h"
#include "src/network/FirstContactStore.h"
#include "src/network/KeyLogStore.h"
#include "src/utils/DmEnvelope.h"
#include "src/controllers/dm/DmConversations.h"
#include "src/controllers/friends/FriendLinkCheck.h"
#include "src/utils/DmControl.h"
#include "src/controllers/AppLockController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/IDmKeyStore.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "ui_chatPage.h"

using synapsys::network::DmHandshakeService;
using synapsys::network::DmSessionStore;
using synapsys::network::DmConversationState;
using synapsys::network::DeviceList;

using synapsys::controller::friends::linkKeysMatch;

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
    reportDamagedPeers();

    // Every conversation, whether or not sessions with the person's devices are held yet.
    for (const QString& peer : dmconv::peers(session_->dmAccountId(), ownUserId())) {
        bool readable = true;
        const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peer, session_->dmMasterKey(), &readable);
        if (!readable) {
            qWarning() << "DM: not restoring the conversation with" << peer << "- its agreement does not open";
            continue;
        }

        // One whose first message has not gone yet (a lookup before a restart) is still a request to write. A friend
        // request's (17h, someone here too) waits for its answer without a row, as it did before the restart.
        const bool waitsForFirst = DmSessionStore::pendingFirstExists(session_->dmAccountId(), peer);
        bool quiet = false;
        if (waitsForFirst) DmSessionStore::loadPendingFirst(session_->dmAccountId(), peer, session_->dmMasterKey(), nullptr, &quiet);

        // Its request as it stood (sent or still waiting for its first message), so the row says "Request sent"
        // before the conversation is opened (17g-2b).
        if (waitsForFirst && !pendingOutgoingDmRequests_.contains(peer)) restorePendingFirst(peer);
        const plexusui::RestoredRow row = plexusui::restoredRow(waitsForFirst, quiet);
        if (row == plexusui::RestoredRow::None) continue;
        emit conversationUpsertRequested(peer, shownNameForUserId(peer),
                                         row == plexusui::RestoredRow::Pending ? DmConversationsModel::SessionState::Pending
                                                                               : DmConversationsModel::SessionState::Active,
                                         state.ephemeral());
        emit conversationVerifiedChanged(peer, verified.contains(peer));

        // Read ahead on another thread, so the first message or the first
        // open of a long history is not read, unsealed and parsed here.
        network::DmHistoryStore::prefetch(session_->dmAccountId(), peer, session_->dmMasterKey());
    }

    // Requests held until verified (17b), under Requests: rows of their own, never a conversation.
    for (const auto& held : network::FirstContactStore::instance().held()) {
        if (dmconv::exists(session_->dmAccountId(), held.fromUserId, ownUserId())) continue;

        // A friend request (17h) shows under Friends; one with a first message not read yet waits for its preview.
        if (friendRequestTest_ && friendRequestTest_(held.fromUserId)) continue;
        if (!held.first.isEmpty() && held.preview.isEmpty() && !held.hasOpk) {
            hiddenHeld_.insert(held.fromUserId);
            continue;
        }
        emit conversationUpsertRequested(held.fromUserId, shownNameForUserId(held.fromUserId),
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
    connect(messageController_, &MessageController::dmRequestAccepted,
        this, &DmSessionController::onDmRequestAccepted);
    connect(messageController_, &MessageController::dmRequestRejected,
        this, &DmSessionController::onDmRequestRejected);
    connect(messageController_, &MessageController::dmSessionEnded, this, [this](const QString& from, const QString& to) {
        // One's own device's ending is read from its sealed marker, not from here; but a request it canceled (17g-3b)
        // has no conversation to carry one: a request of this account still out to that person goes here too.
        if (to.isEmpty()) onDmSessionEndNoticed(from);
        else if (from == ownUserId() && outgoingRequestHere(to)) dropOutgoingRequest(to);
    });
    connect(messageController_, &MessageController::deviceFrame, this, &DmSessionController::onDeviceFrame);
    connect(messageController_, &MessageController::dmRequestGone, this, &DmSessionController::onRequestGone);

    // Lookups typed before the linked servers were known go once they are (17g-2).
    connect(messageController_, &MessageController::plexusPeersAnswered, this, [this] {
        if (!lookupsWaiting_.isEmpty()) flushWaitingLookups(false);
    });

    // What was asked on a connection that ended is answered on none: asked again when needed.
    connect(socketManager_, &network::SocketManager::connectionEnded, this, [this] {
        bundleWanted_.clear();
        listWanted_.clear();

        // A first-contact check waiting on this connection is not answered on the next (FirstContactController says so).
        identityWanted_.clear();

        // Lookups and previews asked on it are not answered either: a preview is asked again when the row is picked.
        lookups_.clear();
        previewWanted_.clear();
        previewAsked_.clear();
    });

    connect(ui_->dmConversationsView, &DmConversationsView::endSessionRequested,
        this, &DmSessionController::endDmSession);
    connect(ui_->dmConversationsView, &DmConversationsView::cancelRequestRequested,
        this, &DmSessionController::askCancelRequest);
    connect(ui_->dmConversationsView, &DmConversationsView::verifyIdentityRequested,
        this, &DmSessionController::showSafetyNumber);
}

void DmSessionController::showSafetyNumber(const QString& userId) {
    const QString accountId = session_->dmAccountId();
    const QByteArray masterKey = session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty()) return;

    const auto peer = network::DmPeerIdentityStore::load(accountId, userId, masterKey);
    reportDamagedPeers();
    if (!peer.isValid()) {
        // Nothing pinned yet: no keys have been exchanged with this person, so
        // there is no number for the two of you to compare.
        prompts_->warn(
            QCoreApplication::translate("DmSessionController", "messageBox.noSafetyNumber.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.noSafetyNumber.body"));
        return;
    }

    const QString number = network::DmPeerIdentityStore::safetyNumber(
        self(), session_->dmIdentity().dhPublicKey, session_->dmIdentity().signPublicKey,
        here(userId), peer.dhPublicKey, peer.signPublicKey);

    const QString peerName = usernameForUserId(userId);
    auto* dialog = new SafetyNumberDialog(peerName.isEmpty() ? userId : peerName, number, peer.verified, peer.verifiedAtMs);

    // Rejected means the user closed without deciding - leave the stored state
    // exactly as it was rather than rewriting it with itself. The keys are read
    // again when the answer comes: they must still be the ones the words were of.
    const QByteArray shownDh = peer.dhPublicKey;
    const QByteArray shownSign = peer.signPublicKey;
    connect(dialog, &QDialog::accepted, this, [this, dialog, accountId, userId, shownDh, shownSign] {
        if (session_->dmAccountId() != accountId) return;
        const auto now = network::DmPeerIdentityStore::load(accountId, userId, session_->dmMasterKey());
        if (now.dhPublicKey != shownDh || now.signPublicKey != shownSign) {
            qWarning() << "DM: the keys of" << userId << "changed while their safety words were up; nothing recorded";
            return;
        }
        markVerified(userId, dialog->verified(), QStringLiteral("words"));
    });

    // Its own title, with the cross beside it.
    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, ui_->dmConversationsView->window(), options);
}

// --- First contact (17b-1) ---

QString DmSessionController::safetyNumberFor(const QString& userId) const {
    const QString accountId = session_->dmAccountId();
    if (accountId.isEmpty() || session_->dmMasterKey().isEmpty()) return {};

    const auto peer = network::DmPeerIdentityStore::load(accountId, userId, session_->dmMasterKey());
    if (!peer.isValid()) return {};
    return safetyNumberWith(userId, peer.dhPublicKey, peer.signPublicKey);
}

QString DmSessionController::safetyNumberWith(const QString& userId, const QByteArray& dhPublicKey,
                                              const QByteArray& signPublicKey) const {
    if (dhPublicKey.isEmpty() || signPublicKey.isEmpty() || session_->dmIdentity().dhPublicKey.isEmpty()) return {};
    return network::DmPeerIdentityStore::safetyNumber(self(), session_->dmIdentity().dhPublicKey,
                                                      session_->dmIdentity().signPublicKey, here(userId),
                                                      dhPublicKey, signPublicKey);
}

bool DmSessionController::markVerified(const QString& userId, bool verified, const QString& by) {
    const QString accountId = session_->dmAccountId();
    if (accountId.isEmpty() || session_->dmMasterKey().isEmpty()) return false;

    try {
        network::DmPeerIdentityStore::setVerified(accountId, userId, session_->dmMasterKey(), verified, by);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the verified state of" << userId << "-" << e.what();
        return false;
    }
    emit conversationVerifiedChanged(userId, verified);
    return true;
}

bool DmSessionController::pinVerified(const QString& userId, const QByteArray& dhPublicKey,
                                      const QByteArray& signPublicKey, const QString& by) {
    const QString accountId = session_->dmAccountId();
    const QByteArray masterKey = session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty() || userId == ownUserId()) return false;

    // What a human compared is the key shown now: pinned in place of anything held, then marked.
    const auto held = network::DmPeerIdentityStore::load(accountId, userId, masterKey);
    const bool same = held.isValid() && held.dhPublicKey == dhPublicKey && held.signPublicKey == signPublicKey;

    // A contact link compared nothing with a human: it never replaces a key pinned, and never turns a
    // verification by words or in a call into one by link.
    if (by == QLatin1String("link") && held.isValid()) {
        if (!same) {
            qWarning() << "DM: a contact link for" << userId << "holds another key than the one pinned; not replaced";
            return false;
        }
        if (held.verified) return true;
    }
    try {
        if (!same) {
            const QString knownAs = usernameForUserId(userId);
            network::DmPeerIdentityStore::pin(accountId, userId, masterKey, dhPublicKey, signPublicKey,
                                              knownAs == userId ? QString() : knownAs);
        }
        network::DmPeerIdentityStore::setVerified(accountId, userId, masterKey, true, by);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not pin the checked identity of" << userId << "-" << e.what();
        return false;
    }
    reportDamagedPeers();

    // A key replaced: sessions made with the old one are of no use, and are set up again when needed.
    if (held.isValid() && !same) invalidateSessions(userId);
    emit conversationVerifiedChanged(userId, true);
    return true;
}

void DmSessionController::fetchIdentity(const QString& userId) {
    if (userId.isEmpty() || session_->dmAccountId().isEmpty()) return;
    identityWanted_.insert(userId);
    socketManager_->requestDmIdentity(userId);
}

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
    emit conversationUpsertRequested(fromUserId, shownNameForUserId(fromUserId), DmConversationsModel::SessionState::Held, held.ephemeral);
    emit requestHeld(fromUserId);
}

void DmSessionController::acceptHeld(const QString& userId) {
    auto& store = network::FirstContactStore::instance();
    const std::optional<network::FirstContactStore::HeldRequest> held = store.heldFrom(userId);
    if (!held) return;

    // Held on (with its first message) until the session is made: an identity that does not come, or does not
    // check out, leaves it as it was, with Accept to try again.
    store.setAcceptFailed(userId, false);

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
    pendingIncomingDmRequests_[userId] = p;
    socketManager_->requestDmIdentity(userId);
}

void DmSessionController::declineHeld(const QString& userId) {
    auto& store = network::FirstContactStore::instance();
    const std::optional<network::FirstContactStore::HeldRequest> held = store.heldFrom(userId);
    if (!held) return;
    store.drop(userId);

    // From a linked server, Delete is silent (17g-2a decision 13): the home server drops its row and relays
    // nothing, so the sender never learns it was seen.
    socketManager_->sendDmRequestReject(userId, held->fromDeviceId);
    if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(userId, false));
    afterDecline(userId);
}

void DmSessionController::afterDecline(const QString& userId) {
    // No conversation here: the row goes. One still here: Active again, so a forged or repeated request never hides it.
    if (plexuspeople::afterDecline(dmconv::exists(session_->dmAccountId(), userId, ownUserId())) == plexuspeople::AfterDecline::RemoveRow)
        emit conversationRemoved(userId);
    else
        emit conversationSessionStateChanged(userId, DmConversationsModel::SessionState::Active);
}

void DmSessionController::refreshVerifiedBadge(const QString& userId) {
    const QString accountId = session_->dmAccountId();
    const QByteArray masterKey = session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty()) return;

    const auto peer = network::DmPeerIdentityStore::load(accountId, userId, masterKey);
    emit conversationVerifiedChanged(userId, peer.isValid() && peer.verified);
    reportDamagedPeers();
}

void DmSessionController::reportDamagedPeers() {
    if (!network::DmPeerIdentityStore::takeDamaged()) return;

    QMetaObject::invokeMethod(this, [this] {
        prompts_->warn(
            QCoreApplication::translate("DmSessionController", "messageBox.dmPeersDamaged.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.dmPeersDamaged.body"));
    }, Qt::QueuedConnection);
}

QString DmSessionController::usernameForUserId(const QString& userId) const {
    // Someone on a linked server: "name@alias" as their server last told it (17g-2).
    if (network::peer::isRemote(userId)) return network::PlexusPeersStore::instance().shownName(userId);
    // The roster keeps its members by id: a lookup, not a walk over every row.
    const QString name = uiController_->getUsersTreeModel()->usernameOf(userId.toULongLong());
    return name.isEmpty() ? userId : name;
}

QString DmSessionController::shownNameForUserId(const QString& userId) const {
    // Someone on a linked server: "name@alias" as their server last told it (17g-2).
    if (network::peer::isRemote(userId)) return network::PlexusPeersStore::instance().shownName(userId);
    // For what is only shown: lists, the bar above a conversation, its events.
    // Questions about who someone is name them by username, which nobody else can wear.
    const QString shown = uiController_->getUsersTreeModel()->shownNameOf(userId.toULongLong());
    return shown.isEmpty() ? usernameForUserId(userId) : shown;
}

QString DmSessionController::ownUserId() const {
    return QString::number(session_->user().userId());
}

void DmSessionController::requestStartDm(const QString& userId, const QString& username) {
    Q_UNUSED(username)

    if (dmconv::exists(session_->dmAccountId(), userId, ownUserId()) || pendingOutgoingDmRequests_.contains(userId)) {
        emit conversationOpenRequested(userId);
        return;
    }

    // Saved history by default; either person can ask to stop saving it later.
    startDmRequest(userId, false);
}

void DmSessionController::startDmRequest(const QString& targetUserId, bool ephemeral) {
    if (targetUserId.isEmpty() || targetUserId == ownUserId()) return;

    if (dmconv::exists(session_->dmAccountId(), targetUserId, ownUserId()) || pendingOutgoingDmRequests_.contains(targetUserId)) {
        emit conversationOpenRequested(targetUserId);
        return;
    }

    QString displayName = shownNameForUserId(targetUserId);
    emit conversationUpsertRequested(targetUserId, displayName, DmConversationsModel::SessionState::Pending, ephemeral);
    refreshVerifiedBadge(targetUserId);

    session_->setPendingOutgoingDmMode(targetUserId, ephemeral);
    emit conversationOpenRequested(targetUserId);

    socketManager_->requestPrekeyBundle(targetUserId);
}

bool DmSessionController::trustPeerIdentity(const QString& userId,
                                            const QByteArray& dhPublicKey,
                                            const QByteArray& signPublicKey)
{
    const QString accountId = session_->dmAccountId();
    const QByteArray masterKey = session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty()) {
        qWarning() << "No open vault; refusing to agree a DM key with" << userId;
        return false;
    }

    using Trust = network::DmPeerIdentityStore::Trust;
    const Trust trust = network::DmPeerIdentityStore::check(
        accountId, userId, masterKey, dhPublicKey, signPublicKey);

    // The id this name is known under from the roster; the id itself when it has none.
    const QString knownAs = usernameForUserId(userId);
    const QString name = knownAs == userId ? QString() : knownAs;

    reportDamagedPeers();

    // A key is agreed on only once it is pinned: one that cannot be written
    // (a full disk, a read-only folder) ends the handshake, not the app.
    const auto pinKeys = [&]() {
        try {
            network::DmPeerIdentityStore::pin(accountId, userId, masterKey, dhPublicKey, signPublicKey, name);
            return true;
        } catch (const std::exception& e) {
            qWarning() << "DM: could not pin the identity of" << userId << "-" << e.what();
            return false;
        }
    };

    // A name that could not be written is no reason to refuse a key that matches.
    if (trust == Trust::Match) {
        try {
            network::DmPeerIdentityStore::noteName(accountId, userId, masterKey, name);
        } catch (const std::exception& e) {
            qWarning() << "DM: could not note the name of" << userId << "-" << e.what();
        }
        return true;
    }

    if (trust == Trust::FirstContact) {
        // First contact for these keys, but the name is one already talked
        // to under another account: the server says who goes by which name,
        // so the user is told, and nothing is pinned unless they go on.
        if (network::DmPeerIdentityStore::nameTakenByAnother(accountId, userId, masterKey, name)) {
            const bool goOn = prompts_->confirm(
                QCoreApplication::translate("DmSessionController", "messageBox.dmSameNameNewAccount.title"),
                QCoreApplication::translate("DmSessionController", "messageBox.dmSameNameNewAccount.body").arg(name));
            if (!goOn) return false;
            if (session_->dmAccountId() != accountId || !network::LocalVault::isSucceededBy(masterKey, session_->dmMasterKey())) return false;
        }

        if (!pinKeys()) return false;
        qInfo() << "Pinned DM identity for" << userId
                << "- safety number"
                << network::DmPeerIdentityStore::safetyNumber(
                       self(), session_->dmIdentity().dhPublicKey, session_->dmIdentity().signPublicKey,
                       here(userId), dhPublicKey, signPublicKey);
        return true;
    }

    // Legitimate after the peer reinstalls or recovers, and indistinguishable
    // from a server handing us a key it can read. Only the user can tell those
    // apart, so ask, and make the stakes plain.
    const QString peerName = usernameForUserId(userId);
    const bool accept = prompts_->confirm(
        QCoreApplication::translate("DmSessionController", "messageBox.dmIdentityChanged.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.dmIdentityChanged.body")
            .arg(peerName.isEmpty() ? userId : peerName)
    );

    if (!accept) {
        qWarning() << "DM identity change rejected for" << userId << "- no key agreed.";
        return false;
    }

    // The question waited for the user, and everything went on meanwhile:
    // the login may have ended, or another account opened its vault. A key a
    // rotation replaced meanwhile is still this vault's.
    if (session_->dmAccountId() != accountId || !network::LocalVault::isSucceededBy(masterKey, session_->dmMasterKey())) {
        qWarning() << "The account changed while the identity question was up; not pinning for" << userId;
        return false;
    }

    if (!pinKeys()) return false;
    qWarning() << "DM identity change accepted for" << userId << "- new safety number"
               << network::DmPeerIdentityStore::safetyNumber(
                      self(), session_->dmIdentity().dhPublicKey, session_->dmIdentity().signPublicKey,
                      here(userId), dhPublicKey, signPublicKey);
    return true;
}

// --- Device sessions ---

bool DmSessionController::sessionsReady(const QString& userId) const {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || userId.isEmpty() || bundleWanted_.contains(userId) || stale_.contains(userId)) return false;

    const std::optional<DeviceList> list = DeviceList::cached(account, userId, session_->dmMasterKey());
    if (!list) return false;

    // Handled at this version this login: what the bundle had is all there is, sessions or none.
    const auto handled = handledAt_.constFind(userId);
    if (handled != handledAt_.constEnd() && *handled == list->version) return true;

    // After a restart: the sessions held, if any device on the list kept has one.
    const bool own = userId == ownUserId();
    const QStringList held = dmwire::targets(DmSessionStore::devices(account, userId), list->ids,
                                             own ? session_->dmDeviceId() : QString());
    if (own && list->ids.size() == 1 && list->ids.first() == session_->dmDeviceId()) return true;
    return !held.isEmpty();
}

void DmSessionController::prepareSessions(const QString& userId) {
    if (userId.isEmpty() || bundleWanted_.contains(userId) || session_->dmAccountId().isEmpty()) return;
    bundleWanted_.insert(userId);
    socketManager_->requestPrekeyBundle(userId);
}

void DmSessionController::invalidateSessions(const QString& userId) {
    if (userId.isEmpty()) return;
    stale_.insert(userId);
    handledAt_.remove(userId);
}

void DmSessionController::resetDeviceSession(const QString& userId, const QString& deviceId) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || userId.isEmpty() || deviceId.isEmpty()) return;

    // Its next request replaces what the device holds, whatever that is.
    DmSessionStore::remove(account, userId, deviceId);
    replacing_.insert(userId + QLatin1Char('/') + deviceId);
    while (replacing_.size() > 256) replacing_.erase(replacing_.begin());

    invalidateSessions(userId);
    prepareSessions(userId);
}

DeviceList::Update DmSessionController::keepList(const QString& userId, const DeviceList& list) {
    const QString account = session_->dmAccountId();
    const DeviceList::Update update = DeviceList::remember(account, userId, session_->dmMasterKey(), list);
    if (!update.accepted()) {
        qWarning() << "DM: refusing a device list for" << userId << "older than one already seen (status"
                   << int(update.status) << ")";
        return update;
    }

    // A device no longer listed has no session any more: whatever it still
    // holds, nothing new is sealed for it.
    for (const QString& device : DmSessionStore::devices(account, userId)) {
        if (list.contains(device)) continue;
        DmSessionStore::remove(account, userId, device);
        qInfo() << "DM: dropped the session with a removed device of" << userId;
    }

    // A session set up before its device was listed stays only if it is listed now.
    if (auto it = unlistedSessions_.find(userId); it != unlistedSessions_.end()) {
        it->clear();
        unlistedSessions_.erase(it);
    }
    return update;
}

int DmSessionController::setUpDeviceSessions(const QString& userId, const QByteArray& dhPublicKey,
                                             const DmHandshakeService::VerifiedBundle& verified) {
    const QString account = session_->dmAccountId();
    const QString ownDevice = session_->dmDeviceId();
    int started = 0;

    for (const network::DmDeviceBundle& part : verified.devices) {
        const QString device = QString::fromLatin1(part.deviceId);
        if (device == ownDevice || DmSessionStore::exists(account, userId, device)) continue;

        try {
            // Silent: the conversation is agreed already, or these are one's own devices.
            // The mode lives in the conversation's agreement, not in each device's key.
            DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
                session_->dmIdentity().dhPrivateKey, dhPublicKey, part.spkPublicKey, !part.opkPublicKey.isEmpty(),
                part.opkPublicKey, false, ownDevice, device);

            // Used at once: the responder completes on the request, which reaches it before the message.
            DmSessionStore::store(account, userId, device, session_->dmMasterKey(),
                                  crypto::DmRatchet::initiator(result.sessionKey, part.spkPublicKey));
            sodium_memzero(result.sessionKey.data(), static_cast<size_t>(result.sessionKey.size()));

            // One this device dropped: the other side takes this one over, rather than keeping both.
            const bool replaces = replacing_.remove(userId + QLatin1Char('/') + device);
            socketManager_->sendDmRequest(userId, device, true, result.ephemeralPublicKey, part.spkKeyId,
                                          !part.opkPublicKey.isEmpty(), part.opkKeyId, false, replaces);
            ++started;
        } catch (const std::exception& e) {
            qWarning() << "DM: could not set up a session with a device of" << userId << "-" << e.what();
        }
    }
    return started;
}

void DmSessionController::onPrekeyBundleReceived(const dmwire::Bundle& bundle) {
    const QString userId = bundle.userId;
    const bool own = userId == ownUserId();
    const bool newConversation = !own && session_->hasPendingOutgoingDmMode(userId);
    const bool forSessions = bundleWanted_.contains(userId);
    const bool friendFirst = !own && !newConversation && friendFirst_.contains(userId);
    const QByteArray friendPin = friendFirst ? friendPins_.take(userId) : QByteArray();

    // Only for someone this side asked about: a bundle nobody asked for
    // would otherwise start a conversation, or a session, on the server's say-so.
    if (!newConversation && !forSessions && !friendFirst) {
        qWarning() << "Ignoring a prekey bundle for" << userId << "that was not asked for";
        return;
    }
    bundleWanted_.remove(userId);

    const auto failSessions = [&](const QString& why) {
        if (forSessions) emit deviceSessionsFailed(userId, why);
        if (friendFirst && friendFirst_.remove(userId)) emit friendFirstFailed(userId, why);
    };

    // Their server's key: this one's, or the linked server's they are on (17g-2).
    const QByteArray serverKey = socketManager_->serverKeyOf(userId);
    if (serverKey.isEmpty() || session_->dmAccountId().isEmpty()) {
        qWarning() << "No pinned server key or vault, refusing prekey bundle for" << userId;
        if (newConversation) {
            session_->clearPendingOutgoingDmMode(userId);
            emit conversationRemoved(userId);
        }
        failSessions(QStringLiteral("NO_VAULT"));
        return;
    }

    const bool ephemeral = newConversation ? session_->takePendingOutgoingDmMode(userId) : false;

    try {
        const DmHandshakeService::VerifiedBundle verified = DmHandshakeService::verifyBundle(
            serverKey, network::peer::userIdOf(userId).toUtf8(), bundle.dhPublicKey, bundle.signPublicKey, bundle.list, bundle.devices,
            bundle.timestampMs, bundle.serverSignature);

        // Both in the key log, under heads the server signed (17b-2): without that, as good as a bad signature.
        if (!dmwire::bundleLogged(bundle, serverKey)) throw std::runtime_error("the bundle is not proven in the key log");

        // One's own: the keys this device holds, or the server is making them up.
        // Anyone else's: pinned, or asked about.
        if (own) {
            if (bundle.dhPublicKey != session_->dmIdentity().dhPublicKey
                || bundle.signPublicKey != session_->dmIdentity().signPublicKey)
                throw std::runtime_error("own bundle carries other identity keys");
        } else {
            // A friend request from a contact link (17h): keys that are not the link's are refused before anything is
            // pinned, as opening the link refuses them.
            if (!friendPin.isEmpty() && !linkKeysMatch(friendPin, bundle.dhPublicKey, bundle.signPublicKey)) {
                qWarning() << "DM: the keys found for" << userId << "are not the contact link's; nothing pinned";
                failSessions(QStringLiteral("KEY_MISMATCH"));
                return;
            }

            const bool changed = network::DmPeerIdentityStore::check(session_->dmAccountId(), userId, session_->dmMasterKey(),
                                                                     bundle.dhPublicKey, bundle.signPublicKey)
                                 == network::DmPeerIdentityStore::Trust::Changed;
            if (!trustPeerIdentity(userId, bundle.dhPublicKey, bundle.signPublicKey)) {
                if (newConversation) emit conversationRemoved(userId);
                failSessions(QStringLiteral("UNTRUSTED"));
                return;
            }

            // New identity keys: every session with the old ones is of no use.
            if (changed) DmSessionStore::removeAll(session_->dmAccountId(), userId);
        }

        // Never an older list than one seen before: a server hiding a device, or bringing a removed one back.
        if (!keepList(userId, verified.list).accepted()) {
            if (newConversation) emit conversationRemoved(userId);
            failSessions(QStringLiteral("STALE_LIST"));
            return;
        }

        // A friend request (17h): sessions made at once, the request itself to go with its first message.
        if (friendFirst) {
            friendFirst_.remove(userId);
            setUpLocalFirst(bundle, verified);
            if (forSessions) emit deviceSessionsReady(userId);
            return;
        }

        if (!newConversation) {
            const int started = setUpDeviceSessions(userId, bundle.dhPublicKey, verified);
            stale_.remove(userId);
            handledAt_.insert(userId, verified.list.version);
            if (started > 0) emit deviceSessionsStarted(userId);
            emit deviceSessionsReady(userId);
            return;
        }

        // A new conversation: the person is asked once per device of theirs; any one answers.
        PendingOutgoingDmRequest pending;
        pending.ephemeral = ephemeral;
        for (const network::DmDeviceBundle& part : verified.devices) {
            const QString device = QString::fromLatin1(part.deviceId);
            DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
                session_->dmIdentity().dhPrivateKey, bundle.dhPublicKey, part.spkPublicKey, !part.opkPublicKey.isEmpty(),
                part.opkPublicKey, ephemeral, session_->dmDeviceId(), device);
            pending.parts.insert(device, { result.sessionKey, part.spkPublicKey });
            socketManager_->sendDmRequest(userId, device, false, result.ephemeralPublicKey, part.spkKeyId,
                                          !part.opkPublicKey.isEmpty(), part.opkKeyId, ephemeral);
        }

        if (pending.parts.isEmpty()) {
            qWarning() << "DM request to" << userId << "not sent: no device of theirs can be reached yet";
            emit conversationRemoved(userId);
            prompts_->warn(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.title"),
                           QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.body"));
            return;
        }

        handledAt_.insert(userId, verified.list.version);
        pendingOutgoingDmRequests_[userId] = pending;
        qInfo() << "DM request sent to" << pending.parts.size() << "device(s) of" << userId;
    } catch (const std::exception& e) {
        qWarning() << "Failed to use the prekey bundle of" << userId << ":" << e.what();
        if (newConversation) emit conversationRemoved(userId);
        failSessions(QStringLiteral("INVALID_BUNDLE"));
    }
}

void DmSessionController::onPrekeyBundleFailed(const QString& userId, const QString& error) {
    if (friendFirst_.remove(userId)) {
        friendPins_.remove(userId);
        emit friendFirstFailed(userId, error);
    }

    if (bundleWanted_.remove(userId)) {
        // One's own list with no other device: there is nobody else to reach.
        if (userId == ownUserId() && error == QLatin1String("NO_PREKEY_BUNDLE")) {
            const auto list = DeviceList::cached(session_->dmAccountId(), userId, session_->dmMasterKey());
            if (list) {
                stale_.remove(userId);
                handledAt_.insert(userId, list->version);
                emit deviceSessionsReady(userId);
                return;
            }
        }
        qWarning() << "Prekey bundle fetch for device sessions failed for" << userId << ":" << error;
        emit deviceSessionsFailed(userId, error);
        return;
    }

    if (!session_->hasPendingOutgoingDmMode(userId)) return;

    session_->clearPendingOutgoingDmMode(userId);
    qWarning() << "Prekey bundle fetch failed for" << userId << ":" << error;
    emit conversationRemoved(userId);

    QString reason = (error == "RATE_LIMITED")
        ? QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.rateLimited")
        : QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.body");
    prompts_->warn(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.title"), reason);
}

void DmSessionController::onDeviceGone(const QString& userId, const QString& deviceId) {
    if (userId.isEmpty() || session_->dmAccountId().isEmpty()) return;
    DmSessionStore::remove(session_->dmAccountId(), userId, deviceId);
    invalidateSessions(userId);
}

// --- Device lists ---

void DmSessionController::onDeviceFrame(quint32 magic, const QJsonObject& obj) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || session_->dmMasterKey().isEmpty()) return;

    if (magic == MAGIC_DEVICE_LIST_CHANGED) {
        const QString userId = obj.value("userId").toString();
        const auto version = dmwire::numberOf(obj.value("version"));
        if (!dmwire::isPeer(userId) || !version) return;

        // Started over: new identity keys, and every old device gone with them.
        if (*version == 0) {
            if (userId != ownUserId()) DmSessionStore::removeAll(account, userId);
            invalidateSessions(userId);
            return;
        }

        const auto held = DeviceList::cached(account, userId, session_->dmMasterKey());
        if (held && held->version >= *version) return;

        invalidateSessions(userId);
        if (!listWanted_.contains(userId)) {
            listWanted_.insert(userId);
            socketManager_->requestDeviceList(userId);
        }
        return;
    }

    if (magic != MAGIC_DEVICE_LIST_FETCH_RESPONSE) return;

    const QString userId = obj.value("userId").toString();
    if (!listWanted_.remove(userId)) return;
    if (obj.value("status").toString() != QLatin1String("success")) return;

    const std::optional<dmwire::ListAnswer> answer = dmwire::parseListAnswer(obj);
    if (!answer || !dmwire::listAnswerSigned(*answer, socketManager_->serverKeyOf(userId))) {
        qWarning() << "DM: a device list for" << userId << "did not verify; ignored";
        return;
    }

    // Signed by the identity key held for them: one's own, or the pinned one.
    const bool own = userId == ownUserId();
    QByteArray signKey = own ? session_->dmIdentity().signPublicKey : QByteArray();
    if (!own) {
        const auto peer = network::DmPeerIdentityStore::load(account, userId, session_->dmMasterKey());
        if (peer.isValid()) signKey = peer.signPublicKey;
    }
    if (signKey.isEmpty() || !answer->list.verify(signKey, socketManager_->serverKeyOf(userId), network::peer::userIdOf(userId))) {
        qWarning() << "DM: the device list of" << userId << "is not signed by the identity key held; ignored";
        return;
    }

    const DeviceList::Update update = keepList(userId, answer->list);
    if (update.status != DeviceList::Update::Status::Newer) return;

    // Said in the conversation, without names or a count: safety words stay.
    if (!own && dmconv::exists(account, userId, ownUserId()))
        emit peerDevicesChanged(userId, !update.added.isEmpty(), !update.removed.isEmpty());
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
    // held like one (17g-2).
    if (r.device && network::peer::isRemote(fromUserId) && !dmconv::exists(session_->dmAccountId(), fromUserId, ownUserId())) {
        // ... except while this account's own request to them is out (another own device sent it, 17g-3 E2E) or the
        // home server closed the conversation here: then it is kept until their accept makes the conversation, and
        // completed then, as on a first acceptance. Never a Requests card (nor a hidden row) for it.
        if (!pendingOutgoingDmRequests_.contains(fromUserId)) restorePendingFirst(fromUserId);
        const auto out = pendingOutgoingDmRequests_.constFind(fromUserId);
        const bool requestOut = out != pendingOutgoingDmRequests_.constEnd() && out->remote && out->firstSent;
        const bool closed = closedTest_ && closedTest_(fromUserId);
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
            emit conversationUpsertRequested(fromUserId, shownNameForUserId(fromUserId), DmConversationsModel::SessionState::Active, false);
            refreshVerifiedBadge(fromUserId);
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

    // From someone on a linked server (17g-2): always held under Requests with its first message, never asked. From
    // someone here with a first message: a friend request (17h), held and read the same way.
    if (network::peer::isRemote(fromUserId) || !r.first.isEmpty()) {
        holdRemoteRequest(r);
        return;
    }

    // The same request again (the server sends what was not acknowledged once
    // more, after a drop): the one already held or answered is not asked
    // about twice. Its frame is still held, if the first one is.
    if (const auto held = pendingIncomingDmRequests_.find(fromUserId);
        held != pendingIncomingDmRequests_.end() && held->ephemeralPublicKey == r.ephemeralPublicKey) {
        const quint64 again = socketManager_->holdMailboxFrame();
        if (again != 0) {
            socketManager_->releaseMailboxFrame(held->mailboxToken == again ? 0 : held->mailboxToken);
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
    pending.mailboxToken = socketManager_->holdMailboxFrame();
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

    // Held here until verified (17b): another own device's answer stands for it too.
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
        prompts_->withdrawDmRequestQuestion(usernameForUserId(peerUserId));
        return;
    }

    // Accepted there: completed here too, once the person's identity is checked; nothing is sent to them.
    it->silent = true;
    it->accepted = true;
    socketManager_->requestDmIdentity(peerUserId);

    // The question still up here has its answer: it goes, and its no is not sent (see askAboutRequest).
    prompts_->withdrawDmRequestQuestion(usernameForUserId(peerUserId));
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

    // A friend's new conversation (17h) is accepted unasked, past the gate: friends land in DMs, never in Requests.
    // One that would replace a conversation held is still asked about below.
    if (isFriend(fromUserId) && !dmconv::exists(accountId, fromUserId, ownUserId())) {
        if (!stillPending()) return;
        qInfo() << "DM request from" << fromUserId << "(a friend) accepted unasked";
        pendingIncomingDmRequests_[fromUserId].accepted = true;
        socketManager_->requestDmIdentity(fromUserId);
        return;
    }

    // "Only accept direct messages from verified contacts" (17b): a new request from someone not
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

    QString displayName = usernameForUserId(fromUserId);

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
        if (!replace) {
            const QString device = pendingIncomingDmRequests_.value(fromUserId).fromDeviceId;
            finishRequest(fromUserId);
            socketManager_->sendDmRequestReject(fromUserId, device);
            if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(fromUserId, false));
            return;
        }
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
        const QString device = pendingIncomingDmRequests_.value(fromUserId).fromDeviceId;
        finishRequest(fromUserId);
        socketManager_->sendDmRequestReject(fromUserId, device);
        if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(fromUserId, false));
    }
}

bool DmSessionController::completeRequest(const QString& userId, const PendingIncomingDmRequest& p,
                                          const QByteArray& dhPublicKey, bool answerKeys) {
    // Made with a key this device no longer holds: it can never be answered.
    // Said so, to its sender, rather than left waiting; the server gets this
    // device's keys in place of the old ones, so asking again works.
    const auto unanswerable = [&] {
        keyStore_->republishPrekeys();
        if (answerKeys) socketManager_->sendDmRequestReject(userId, p.fromDeviceId, QStringLiteral("KEYS"));
    };

    const QByteArray spkPriv = keyStore_->signedPrekeyPrivateKey(p.spkKeyId);
    if (spkPriv.isEmpty()) {
        qWarning() << "DM request from" << userId << "references unknown SPK id" << p.spkKeyId;
        unanswerable();
        return false;
    }

    // A request answered once is not answered again: without a one-time
    // prekey it could be replayed word for word, and would be read again.
    if (!keyStore_->claimHandshake(p.spkKeyId, p.ephemeralPublicKey)) {
        qWarning() << "DM request from" << userId << "repeats one already answered; refused";
        return false;
    }
    rememberAnswered(p.ephemeralPublicKey);

    QByteArray opkPriv;
    if (p.hasOpk) {
        opkPriv = keyStore_->oneTimePrekeyPrivateKey(p.opkKeyId);
        if (opkPriv.isEmpty()) {
            qWarning() << "DM request from" << userId << "references unknown/consumed OPK id" << p.opkKeyId;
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
        if (p.device && !p.replaces && DmSessionStore::exists(account, userId, p.fromDeviceId)) {
            try {
                held = DmSessionStore::load(account, userId, p.fromDeviceId, session_->dmMasterKey());
            } catch (const std::exception& e) {
                qWarning() << "DM: the session held with a device of" << userId << "does not open:" << e.what();
            }
        }
        const bool keep = DmSessionStore::keepsInitiator(ownUserId(), session_->dmDeviceId(), userId, p.fromDeviceId);
        if (DmSessionStore::crosses(held.ratchet, p.device, p.replaces))
            qInfo() << "DM: a session with a device of" << userId << "was set up from both sides at once;"
                    << (keep ? "keeping this side's" : "taking the other side's");
        const DmSessionStore::Session stored = DmSessionStore::afterRequest(held, responder, p.device, p.replaces, keep);
        DmSessionStore::store(account, userId, p.fromDeviceId, session_->dmMasterKey(), stored);

        // A setup of this device's own toward that one, still to be sent, is not needed now.
        replacing_.remove(userId + QLatin1Char('/') + p.fromDeviceId);

        if (p.hasOpk) keyStore_->consumeOneTimePrekey(p.opkKeyId);
        return true;
    } catch (const std::exception& e) {
        qWarning() << "Failed to complete a DM request from" << userId << ":" << e.what();
        return false;
    }
}

void DmSessionController::completeParked(const QString& userId, const QByteArray& dhPublicKey) {
    const QList<PendingIncomingDmRequest> parked = parkedDeviceRequests_.take(userId);
    bool any = false;
    for (const PendingIncomingDmRequest& p : parked) any = completeRequest(userId, p, dhPublicKey, true) || any;
    if (!any || dmconv::exists(session_->dmAccountId(), userId, ownUserId())) return;

    try {
        DmConversationState::store(session_->dmAccountId(), userId, session_->dmMasterKey(), {});
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the conversation with" << userId << "-" << e.what();
    }
    emit conversationUpsertRequested(userId, shownNameForUserId(userId), DmConversationsModel::SessionState::Active, false);
    refreshVerifiedBadge(userId);
}

void DmSessionController::onDmIdentityReceived(
    const QString& userId, const QByteArray& dhPublicKey,
    const QByteArray& signPublicKey, qint64 timestampMs, const QByteArray& serverSignature, const QJsonObject& log)
{
    // Only for a request the user accepted (here or on another own device),
    // or silent device requests parked for it: while the question is still up
    // an answer is the server's own doing, and would settle a conversation
    // nobody agreed to.
    const auto asked = pendingIncomingDmRequests_.constFind(userId);
    const bool forRequest = asked != pendingIncomingDmRequests_.constEnd() && asked->accepted;
    const bool forParked = parkedDeviceRequests_.contains(userId);
    const bool forCheck = identityWanted_.remove(userId);
    const bool forPreview = previewWanted_.remove(userId);
    if (!forRequest && !forParked && !forCheck && !forPreview) {
        qWarning() << "Ignoring an identity answer for" << userId << "that was not asked for";
        return;
    }

    // Signed by their server, under the userId it knows them by (17g-2: a linked server's key for its people).
    QByteArray serverKey = socketManager_->serverKeyOf(userId);
    const QString rawUserId = network::peer::userIdOf(userId);
    const QByteArray payload = synapsys::network::dmIdentityTranscript(rawUserId.toUtf8(), dhPublicKey, signPublicKey, timestampMs);
    const bool signedByServer = serverKey.size() == crypto_sign_PUBLICKEYBYTES && serverSignature.size() == crypto_sign_BYTES
        && crypto_sign_verify_detached(
            reinterpret_cast<const unsigned char*>(serverSignature.constData()),
            reinterpret_cast<const unsigned char*>(payload.constData()), payload.size(),
            reinterpret_cast<const unsigned char*>(serverKey.constData())) == 0
        // And in the key log under a head the server signed (17b-2): without it, as good as a bad signature.
        && network::keylog::verifyIdentity(log, rawUserId, dhPublicKey, signPublicKey, serverKey).has_value();

    // A first-contact check (17b): the keys go to it as fetched, signed; it decides against the link or the words.
    if (forCheck) {
        if (signedByServer) emit identityFetched(userId, dhPublicKey, signPublicKey);
        else emit identityFetchFailed(userId);
        if (!forRequest && !forParked && !forPreview) return;
    }

    // A held request's preview (17g-2): opened with the keys as their server proved them, nothing pinned yet.
    if (forPreview && signedByServer) previewHeld(userId, dhPublicKey);
    else if (forPreview) settleHidden(userId, false);
    if (!forRequest && !forParked) return;

    if (!signedByServer) {
        qWarning() << "Server signature or key log proof invalid on identity response for" << userId;
        if (forRequest) {
            heldAcceptFailed(userId);
            finishRequest(userId);
        }
        parkedDeviceRequests_.remove(userId);
        return;
    }

    // The request this identity is for; trusting it can wait on the user.
    const QByteArray requestKey = pendingIncomingDmRequests_.value(userId).ephemeralPublicKey;
    if (!trustPeerIdentity(userId, dhPublicKey, signPublicKey)) {
        // Only if it is still the one this was for.
        if (forRequest && pendingIncomingDmRequests_.value(userId).ephemeralPublicKey == requestKey) {
            heldAcceptFailed(userId);
            finishRequest(userId);
        }
        parkedDeviceRequests_.remove(userId);
        return;
    }

    if (forParked) completeParked(userId, dhPublicKey);
    if (!forRequest) return;

    // Gone, or replaced by a newer one, while the question was up.
    if (!pendingIncomingDmRequests_.contains(userId)
        || pendingIncomingDmRequests_.value(userId).ephemeralPublicKey != requestKey) {
        qInfo() << "DM request from" << userId << "changed while its identity was being checked; dropped";
        return;
    }

    PendingIncomingDmRequest p = pendingIncomingDmRequests_.take(userId);

    // Answered from here on, whichever way it goes: its frame may be acknowledged.
    rememberAnswered(p.ephemeralPublicKey);
    const QScopeGuard letGo([this, token = p.mailboxToken] { socketManager_->releaseMailboxFrame(token); });

    // A new conversation in place of one there was: the old one's sessions go.
    if (!p.silent) DmSessionStore::removeAll(session_->dmAccountId(), userId);

    if (!completeRequest(userId, p, dhPublicKey, !p.silent)) {
        if (p.fromHeld) {
            network::FirstContactStore::instance().setAcceptFailed(userId, true);
            emit conversationSessionStateChanged(userId, DmConversationsModel::SessionState::Held);
        }
        if (!p.silent && keyStore_->signedPrekeyPrivateKey(p.spkKeyId).isEmpty())
            prompts_->warn(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestUnanswerable.title"),
                QCoreApplication::translate("DmSessionController", "messageBox.dmRequestUnanswerable.body").arg(usernameForUserId(userId)));
        return;
    }

    // A held request is let go only now that its session is made.
    if (p.fromHeld) network::FirstContactStore::instance().drop(userId);

    // In the mode asked for, from the first message, both directions.
    try {
        if (!DmConversationState::exists(session_->dmAccountId(), userId) || !p.silent)
            DmConversationState::store(session_->dmAccountId(), userId, session_->dmMasterKey(),
                                       DmConversationState::State::withHistory(!p.ephemeral));
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the agreement with" << userId << "-" << e.what();
    }

    QString displayName = shownNameForUserId(userId);
    emit conversationUpsertRequested(userId, displayName, DmConversationsModel::SessionState::Active, p.ephemeral);
    // A held request's row (17b) is there already, and an upsert leaves a row as it is: a conversation now.
    emit conversationSessionStateChanged(userId, DmConversationsModel::SessionState::Active);
    refreshVerifiedBadge(userId);
    emit dmSessionEstablished(userId, p.ephemeral);

    // The device that asked hears it from this one; one's other devices are told, and complete theirs silently.
    if (!p.silent) {
        socketManager_->sendDmRequestAccept(userId, p.fromDeviceId);
        if (acceptsSent_.size() >= 64 && !acceptsSent_.contains(userId)) acceptsSent_.erase(acceptsSent_.begin());
        acceptsSent_.insert(userId, QDateTime::currentMSecsSinceEpoch());
        if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(userId, true));
    }

    // From a linked server: the first message it carried is read now, through the session just made (17g-2).
    if (!p.first.isEmpty()) {
        dmwire::Request carried;
        carried.fromUserId = userId;
        carried.fromDeviceId = p.fromDeviceId;
        carried.toDeviceId = session_->dmDeviceId();
        carried.first = p.first;
        if (const std::optional<dmwire::Incoming> first = dmwire::firstOf(carried)) emit firstMessageAccepted(*first);
    }

    qInfo() << "DM session established (responder) with" << userId << (p.silent ? "- answered on another device" : "");
}

void DmSessionController::finishRequest(const QString& userId) {
    const auto it = pendingIncomingDmRequests_.find(userId);
    if (it == pendingIncomingDmRequests_.end()) return;

    const quint64 token = it->mailboxToken;
    rememberAnswered(it->ephemeralPublicKey);
    pendingIncomingDmRequests_.erase(it);
    socketManager_->releaseMailboxFrame(token);
}

crypto::DmAddress DmSessionController::here(const QString& userId) const {
    // Where the person is: their server's key and their id there (17f), for someone here or on a linked server.
    return addressOf(userId);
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

void DmSessionController::onDmIdentityFailed(const QString& userId, const QString& error) {
    qWarning() << "DM identity fetch failed for" << userId << ":" << error;
    if (identityWanted_.remove(userId)) emit identityFetchFailed(userId);
    if (previewWanted_.remove(userId)) settleHidden(userId, false);
    heldAcceptFailed(userId);
    finishRequest(userId);
    parkedDeviceRequests_.remove(userId);
}

void DmSessionController::onDmRequestAccepted(const QString& fromUserId, const QString& fromDeviceId) {
    Q_UNUSED(fromDeviceId)
    if (!pendingOutgoingDmRequests_.contains(fromUserId)) restorePendingFirst(fromUserId);

    // Canceled here a moment ago, and the accept crossed the cancel (17h): not taken, nothing made.
    if (plexusui::acceptAfterCancel(canceledAt_.value(fromUserId), QDateTime::currentMSecsSinceEpoch(),
                                    pendingOutgoingDmRequests_.contains(fromUserId))) {
        qInfo() << "DM: an accept of" << fromUserId << "for a request canceled here; not taken";
        return;
    }

    // A linked server's person accepted a request another own device sent, and this device holds none of it (its
    // peer-pending word missed, or came after the sync log made the conversation): the conversation starts here as on
    // a first acceptance, and this device sets up its own sessions with their devices (17g-3 E2E).
    const QString account = session_->dmAccountId();
    if (plexuspeople::acceptWithoutRequestHere(network::peer::isRemote(fromUserId), network::peer::isUnanswered(fromUserId),
                                               dmconv::exists(account, fromUserId, ownUserId()), DmSessionStore::existsAny(account, fromUserId),
                                               pendingOutgoingDmRequests_.contains(fromUserId))
        == plexuspeople::AcceptStep::Adopt) {
        adoptAcceptElsewhere(fromUserId);
        return;
    }
    if (!pendingOutgoingDmRequests_.contains(fromUserId)) return;

    // To a linked server: an accept for a request that never went is nobody's (its sessions are stored already).
    if (pendingOutgoingDmRequests_.value(fromUserId).remote && !pendingOutgoingDmRequests_.value(fromUserId).firstSent) return;

    PendingOutgoingDmRequest p = pendingOutgoingDmRequests_.take(fromUserId);

    // A friend request's conversation (17h) had no row while it waited, nor has one with no agreement yet: known before
    // the sessions below are stored (a quiet request's are stored already, so "a conversation here" says nothing).
    const bool rowless = plexusui::rowOnAccept(p.quiet, DmConversationState::exists(session_->dmAccountId(), fromUserId));

    // Every device that was asked: the one that answered tells the others, which complete silently.
    try {
        for (auto it = p.parts.begin(); it != p.parts.end(); ++it) {
            DmSessionStore::store(session_->dmAccountId(), fromUserId, it.key(), session_->dmMasterKey(),
                                  crypto::DmRatchet::initiator(it->sessionKey, it->peerSpkPublicKey));
            sodium_memzero(it->sessionKey.data(), static_cast<size_t>(it->sessionKey.size()));
        }
        DmConversationState::store(session_->dmAccountId(), fromUserId, session_->dmMasterKey(),
                                   DmConversationState::State::withHistory(!p.ephemeral));
        if (p.remote) DmSessionStore::removePendingFirst(session_->dmAccountId(), fromUserId);

        // It has one now; any other's is there already (an upsert leaves it as it is).
        if (rowless) {
            emit conversationUpsertRequested(fromUserId, shownNameForUserId(fromUserId), DmConversationsModel::SessionState::Active,
                                             p.ephemeral);
            refreshVerifiedBadge(fromUserId);
        }

        // One's other devices: the request is over there too (they hold it as pending, 17g-2b).
        if (p.remote && network::peer::isRemote(fromUserId)) emit remotePendingChanged(fromUserId, false);
        emit conversationSessionStateChanged(fromUserId, DmConversationsModel::SessionState::Active);
        emit dmSessionEstablished(fromUserId, p.ephemeral);
        emit outgoingRequestAccepted(fromUserId);
        takeParkedDevices(fromUserId);

        qInfo() << "DM request accepted by" << fromUserId;
    } catch (const std::exception& e) {
        qWarning() << "Failed to persist accepted session with" << fromUserId << ":" << e.what();
    }
}

void DmSessionController::adoptAcceptElsewhere(const QString& peer) {
    const QString account = session_->dmAccountId();
    try {
        if (!dmconv::exists(account, peer, ownUserId()))
            DmConversationState::store(account, peer, session_->dmMasterKey(), DmConversationState::State::withHistory(true));
        DmSessionStore::removePendingFirst(account, peer);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not take another device's accepted request:" << e.what();
        return;
    }

    // The row (made now, or kept closed from before) is Active, and this device's own sessions are set up.
    emit conversationUpsertRequested(peer, shownNameForUserId(peer), DmConversationsModel::SessionState::Active, false);
    emit conversationSessionStateChanged(peer, DmConversationsModel::SessionState::Active);
    emit outgoingRequestAccepted(peer);
    refreshVerifiedBadge(peer);
    takeParkedDevices(peer);
    qInfo() << "Plexus: another device's request was accepted by" << peer << "- taken here";
}

void DmSessionController::takeParkedDevices(const QString& peer) {
    // Their device sessions kept until now: completed as any device session of a conversation here.
    const QList<dmwire::Request> parked = devicesBeforeAccept_.take(peer);
    for (const dmwire::Request& r : parked) onDmRequestReceived(r);
}

void DmSessionController::onDmRequestRejected(const QString& fromUserId, const QString& fromDeviceId, const QString& reason) {
    const bool keys = reason == QLatin1String("KEYS");
    if (!pendingOutgoingDmRequests_.contains(fromUserId)) restorePendingFirst(fromUserId);

    // A silent device session its device could not answer: set up again at the next send.
    if (!pendingOutgoingDmRequests_.contains(fromUserId)) {
        if (keys && DmSessionStore::exists(session_->dmAccountId(), fromUserId, fromDeviceId)) {
            DmSessionStore::remove(session_->dmAccountId(), fromUserId, fromDeviceId);
            invalidateSessions(fromUserId);
        }
        return;
    }

    // One device could not answer; the others still may.
    if (keys) {
        auto& parts = pendingOutgoingDmRequests_[fromUserId].parts;
        if (auto part = parts.find(fromDeviceId); part != parts.end()) {
            sodium_memzero(part->sessionKey.data(), static_cast<size_t>(part->sessionKey.size()));
            parts.erase(part);
        }
        if (!parts.isEmpty()) return;
    }

    PendingOutgoingDmRequest p = pendingOutgoingDmRequests_.take(fromUserId);
    for (auto& part : p.parts) sodium_memzero(part.sessionKey.data(), static_cast<size_t>(part.sessionKey.size()));
    if (p.remote) DmSessionStore::removePendingFirst(session_->dmAccountId(), fromUserId);
    if (p.remote && network::peer::isRemote(fromUserId)) emit remotePendingChanged(fromUserId, false);
    emit conversationDismissed(fromUserId);

    // A friend request (17h) had no row and asks nothing: it stays under Friends › Pending until the user cancels it.
    if (p.quiet) {
        qInfo() << "DM: a friend request to" << fromUserId << "could not be answered" << (keys ? "(keys)" : "(declined)");
        return;
    }

    QString displayName = usernameForUserId(fromUserId);

    // Not declined: their device could not answer a request made with keys it no longer had.
    if (keys) {
        prompts_->info(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestRetry.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.dmRequestRetry.body").arg(displayName));
        return;
    }

    prompts_->info(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestDeclined.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.dmRequestDeclined.body").arg(displayName));
}

void DmSessionController::onDmSessionEndNoticed(const QString& fromUserId) {
    // The server's word alone ends no conversation: the peer says so inside it, and that is what removes the session.
    // If that marker never comes, the session lingers until the peer starts a new one. A request of theirs with no
    // conversation (17g-3b: they canceled it) goes at once, silently: held under Requests, or being asked about.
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
                socketManager_->releaseMailboxFrame(p.mailboxToken);

                // Its question, if it is up, goes too: nothing is left to answer.
                prompts_->withdrawDmRequestQuestion(usernameForUserId(fromUserId));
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

bool DmSessionController::outgoingRequestHere(const QString& peerUserId) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || !network::peer::isKey(peerUserId)) return false;
    if (pendingOutgoingDmRequests_.contains(peerUserId)) return true;

    // Kept on disk: a linked server's person's request, or a friend request to someone here (17h).
    return DmSessionStore::pendingFirstExists(account, peerUserId);
}

bool DmSessionController::conversationAgreed(const QString& peer) {
    return plexusui::conversationAgreed(dmconv::exists(session_->dmAccountId(), peer, ownUserId()), outgoingRequestHere(peer));
}

bool DmSessionController::quietRequestTo(const QString& peer) {
    if (!pendingOutgoingDmRequests_.contains(peer)) restorePendingFirst(peer);
    const auto it = pendingOutgoingDmRequests_.constFind(peer);
    if (it != pendingOutgoingDmRequests_.constEnd()) return it->quiet;

    // Kept on disk but not restorable into memory (its sessions gone): still a friend request's.
    bool quiet = false;
    if (DmSessionStore::pendingFirstExists(session_->dmAccountId(), peer))
        DmSessionStore::loadPendingFirst(session_->dmAccountId(), peer, session_->dmMasterKey(), nullptr, &quiet);
    return quiet;
}

void DmSessionController::askCancelRequest(const QString& peerUserId) {
    // A Pending row: a request out, here or (to someone here) from before a restart, which keeps it only in memory.
    if (!network::peer::isKey(peerUserId) || peerUserId == ownUserId()) return;

    // Neutral words: nobody is told; their name is shown as text only (the box is plain text).
    const QString account = session_->dmAccountId();
    const bool yes = prompts_->confirmDanger(QCoreApplication::translate("DmSessionController", "messageBox.cancelRequest.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.cancelRequest.body").arg(shownNameForUserId(peerUserId)),
        QCoreApplication::translate("DmSessionController", "button.cancelRequest"),
        QCoreApplication::translate("DmSessionController", "button.keepRequest"));
    if (yes && session_->dmAccountId() == account) cancelRequest(peerUserId);
}

void DmSessionController::cancelRequest(const QString& peerUserId) {
    if (!network::peer::isKey(peerUserId) || peerUserId == ownUserId() || session_->dmAccountId().isEmpty()) return;

    // Told to the server only when anything reached it: it drops the pair and tells the person's devices, whose
    // clients drop the request without a word.
    const bool remote = network::peer::isRemote(peerUserId);
    if (plexusui::cancelSendsEnd(remote, network::peer::isUnanswered(peerUserId), remote && requestOutstanding(peerUserId)))
        socketManager_->sendDmSessionEnd(peerUserId);

    dropOutgoingRequest(peerUserId);

    // An accept already on its way is not taken (onDmRequestAccepted()).
    if (canceledAt_.size() >= 64 && !canceledAt_.contains(peerUserId)) canceledAt_.erase(canceledAt_.begin());
    canceledAt_.insert(peerUserId, QDateTime::currentMSecsSinceEpoch());

    // One's other devices: by a sealed marker, since there is no conversation to carry an ending.
    if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestCanceled(peerUserId));
}

void DmSessionController::dropOutgoingRequest(const QString& peerUserId) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty()) return;

    // What the request kept in memory, its keys zeroed (as closeByServer() drops one).
    if (auto it = pendingOutgoingDmRequests_.find(peerUserId); it != pendingOutgoingDmRequests_.end()) {
        for (auto& part : it->parts)
            if (!part.sessionKey.isEmpty()) sodium_memzero(part.sessionKey.data(), static_cast<size_t>(part.sessionKey.size()));
        pendingOutgoingDmRequests_.erase(it);
    }

    // What it kept on disk: the first message waiting or sent, the sessions made for it, the agreement.
    DmSessionStore::removePendingFirst(account, peerUserId);
    if (dmconv::exists(account, peerUserId, ownUserId())) dmconv::forget(account, peerUserId);
    session_->clearPendingOutgoingDmMode(peerUserId);

    // What the user wrote with it: a history holding only their own messages (nothing from the person, no line of an
    // earlier conversation) is the request's alone and goes, so a later request never shows them as sent.
    try {
        const auto records = network::DmHistoryStore::load(account, peerUserId, session_->dmMasterKey());
        const QString own = ownUserId();
        const bool onlyOwn = std::all_of(records.cbegin(), records.cend(),
                                         [&own](const auto& r) { return r.event.isEmpty() && r.fromUserId == own; });
        if (!records.isEmpty() && onlyOwn) network::DmHistoryStore::remove(account, peerUserId);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not read the history of the request canceled to" << peerUserId << "-" << e.what();
    }
    emit requestCanceled(peerUserId);
    emit conversationRemoved(peerUserId);
}

void DmSessionController::closeByServer(const QString& peerUserId) {
    if (!network::peer::isRemote(peerUserId) || network::peer::isUnanswered(peerUserId)) return;
    const QString account = session_->dmAccountId();
    if (account.isEmpty()) return;

    // A request of theirs held here goes without a word: their server knows already, and nothing would reach them.
    auto& firstContact = network::FirstContactStore::instance();
    const bool held = firstContact.heldFrom(peerUserId).has_value();
    if (held) firstContact.drop(peerUserId);

    // A request of ours still out to them, and what it kept in memory.
    if (auto it = pendingOutgoingDmRequests_.find(peerUserId); it != pendingOutgoingDmRequests_.end()) {
        for (auto& part : it->parts)
            if (!part.sessionKey.isEmpty()) sodium_memzero(part.sessionKey.data(), static_cast<size_t>(part.sessionKey.size()));
        pendingOutgoingDmRequests_.erase(it);
    }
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

    QString displayName = usernameForUserId(fromUserId);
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
    for (auto& pending : pendingOutgoingDmRequests_)
        for (auto& part : pending.parts)
            if (!part.sessionKey.isEmpty())
                sodium_memzero(part.sessionKey.data(), static_cast<size_t>(part.sessionKey.size()));

    pendingOutgoingDmRequests_.clear();
    pendingIncomingDmRequests_.clear();
    parkedDeviceRequests_.clear();
    devicesBeforeAccept_.clear();
    identityWanted_.clear();
    lookups_.clear();
    linkLookups_.clear();
    linkBundles_.clear();
    acceptsSent_.clear();
    previewWanted_.clear();
    siblingAnswers_.clear();
    bundleWanted_.clear();
    stale_.clear();
    handledAt_.clear();
    listWanted_.clear();
    unlistedSessions_.clear();
}

// --- Linked servers (Plexus, 17g-2) ---

void DmSessionController::lookupRemote(const QString& name, const QString& alias) {
    askRemote(name, alias, QByteArray(), QByteArray());
}

void DmSessionController::lookupRemoteForLink(const QString& name, const QString& alias, const QByteArray& identityFp,
                                              const QByteArray& serverFp) {
    if (identityFp.size() != network::ContactLink::kFingerprintBytes || serverFp.size() != network::ContactLink::kFingerprintBytes) {
        emit remoteLinkChecked(name, alias, int(network::contact::RemoteLinkOutcome::Failed), QString(), {}, {});
        return;
    }
    askRemote(name, alias, identityFp, serverFp);
}

void DmSessionController::askRemote(const QString& name, const QString& alias, const QByteArray& linkIdentityFp,
                                    const QByteArray& linkServerFp) {
    const QString address = network::peer::shown(name, QString(), alias);
    if (session_->dmAccountId().isEmpty()) return;
    const bool forLink = !linkIdentityFp.isEmpty();

    // A server this one does not link with (or no longer): said at once, nothing asked. Right after the start the
    // linked servers may not have been fetched yet: waited for, 10 s at most.
    const auto server = network::PlexusPeersStore::instance().byAlias(alias);
    // A link's lookup goes only to the server its server part names.
    if (forLink && (!server || !network::contact::serverPartIs(linkServerFp, server->fingerprint))) {
        emit remoteLinkChecked(name, alias, int(network::contact::RemoteLinkOutcome::Failed), QString(), {}, {});
        return;
    }
    if (!server && !network::PlexusPeersStore::instance().fetched()) {
        if (lookupsWaiting_.size() < 16) lookupsWaiting_.append(RemoteLookup{ name, alias, QByteArray(), QByteArray(), QString(), 0 });
        socketManager_->sendPlexusDmFrame(MAGIC_PLEXUS_PEERS_FETCH, QJsonObject());
        const quint64 round = ++lookupsWaitRound_;
        QPointer<DmSessionController> self(this);
        QTimer::singleShot(10000, this, [self, round] {
            if (self && self->lookupsWaitRound_ == round) self->flushWaitingLookups(true);
        });
        return;
    }
    if (!server) {
        emit remoteLookupDone(address, dmwire::Lookup::Status::NotLinked);
        return;
    }

    // Asked once at a time per name; a few at most (the server limits them too). A link's lookup in its own map.
    const QString key = server->tag + QLatin1Char('/') + name.toLower();
    QHash<QString, RemoteLookup>& asking = forLink ? linkLookups_ : lookups_;
    if (!asking.contains(key) && asking.size() >= 16) asking.erase(asking.begin());
    asking.insert(key, RemoteLookup{ name, server->alias, linkIdentityFp, linkServerFp, server->tag, ++lookupSeq_ });

    const auto held = network::KeyLogStore::instance().remoteHead(server->key);
    const QJsonObject body{ { "server", server->fingerprint },
                            { "name", name },
                            { "knownSize", static_cast<double>(held ? held->size : 0) } };
    if (!socketManager_->sendPlexusDmFrame(MAGIC_PLEXUS_DM_LOOKUP, body)) {
        asking.remove(key);
        if (forLink) emit remoteLinkChecked(name, server->alias, int(network::contact::RemoteLinkOutcome::Failed), QString(), {}, {});
        else if (friendLookups_.remove(key)) emit friendLookupDone(name, server->alias, QString(), int(dmwire::Lookup::Status::Unreachable));
        else emit remoteLookupDone(address, dmwire::Lookup::Status::Unreachable);
    }
}

void DmSessionController::flushWaitingLookups(bool timedOut) {
    ++lookupsWaitRound_;
    const QList<RemoteLookup> waiting = std::exchange(lookupsWaiting_, {});
    for (const RemoteLookup& l : waiting) {
        if (timedOut && !network::PlexusPeersStore::instance().fetched())
            emit remoteLookupDone(network::peer::shown(l.name, QString(), l.alias), dmwire::Lookup::Status::NotLinked);
        else
            lookupRemote(l.name, l.alias);
    }
}

void DmSessionController::onPlexusLookupAnswered(const QJsonObject& obj) {
    const dmwire::Lookup l = dmwire::parseLookup(obj);
    const auto server = network::PlexusPeersStore::instance().byFingerprint(l.fingerprint);

    // Only an answer to a lookup asked: by its server and the name, as typed (case aside). A typed lookup and a link's
    // of the same name on the same server: the older one takes it (the server answers in order).
    QString key = server ? server->tag + QLatin1Char('/') + l.name.toLower() : QString();
    const auto typedSeq = lookups_.contains(key) ? std::optional<quint64>(lookups_.value(key).seq) : std::nullopt;
    const auto linkSeq = linkLookups_.contains(key) ? std::optional<quint64>(linkLookups_.value(key).seq) : std::nullopt;
    const plexusui::LookupOwner owner = plexusui::lookupOwner(typedSeq, linkSeq);

    // A contact link's lookup: checked against the link before anything is set up (17g-3b). Never by name alone.
    if (owner == plexusui::LookupOwner::Link) {
        answerLinkLookup(linkLookups_.take(key), l);
        return;
    }
    if (owner == plexusui::LookupOwner::None) {
        // NOT_LINKED before any server was named: the one typed lookup of that name, whichever server it went to.
        key.clear();
        for (auto it = lookups_.constBegin(); it != lookups_.constEnd(); ++it)
            if (!server && it->name.compare(l.name, Qt::CaseInsensitive) == 0) key = it.key();
        if (key.isEmpty()) {
            qWarning() << "Plexus: a lookup answer nothing was asked for; ignored";
            return;
        }
    }
    const RemoteLookup asked = lookups_.take(key);
    const QString address = network::peer::shown(asked.name, QString(), asked.alias);

    // A friend request's lookup (17h): set up quietly (no row, nothing opened), or said as it ended; never an address
    // kept for nobody.
    if (friendLookups_.remove(key)) {
        const QByteArray pin = friendPins_.take(key);
        if (l.status == dmwire::Lookup::Status::Found && l.bundle) {
            // A contact link's keys (17h): the ones found must be its, or nothing is pinned or set up.
            if (!pin.isEmpty() && !linkKeysMatch(pin, l.bundle->dhPublicKey, l.bundle->signPublicKey)) {
                qWarning() << "Plexus: the keys" << asked.alias << "hands out for a friend request are not the contact link's";
                emit friendLookupDone(asked.name, asked.alias, QString(), kFriendKeyMismatch);
                return;
            }
            setUpRemote(*l.bundle, true);
            return;
        }
        emit friendLookupDone(asked.name, asked.alias, QString(),
                              int(l.status == dmwire::Lookup::Status::Found ? dmwire::Lookup::Status::Other : l.status));
        return;
    }

    if (l.status == dmwire::Lookup::Status::Found && l.bundle) {
        setUpRemote(*l.bundle);
        return;
    }

    // Not found opens the same pending conversation a found one does (the client never tells: 17g-2a decision 12,
    // 17g-2b); the others are said.
    if (l.status == dmwire::Lookup::Status::NotFound) {
        setUpUnanswered(asked.name, asked.alias);
        return;
    }
    qInfo() << "Plexus: a lookup on" << asked.alias << "ended with status" << int(l.status);
    emit remoteLookupDone(address, l.status == dmwire::Lookup::Status::Found ? dmwire::Lookup::Status::Other : l.status);
}

void DmSessionController::answerLinkLookup(const RemoteLookup& asked, const dmwire::Lookup& l) {
    using network::contact::RemoteLinkOutcome;
    const bool found = l.status == dmwire::Lookup::Status::Found && l.bundle;
    if (!found) {
        // Not found, or not asked: no keys to compare, nothing set up. A server that says nothing of a name looks the same.
        const bool none = l.status == dmwire::Lookup::Status::NotFound;
        emit remoteLinkChecked(asked.name, asked.alias, int(none ? RemoteLinkOutcome::NoKeys : RemoteLinkOutcome::Failed), QString(), {}, {});
        return;
    }

    // Signed by the linked server whose fingerprint the link names, and proven in its key log: as setUpRemote()
    // checks a found one, but nothing is pinned or stored here.
    const dmwire::Bundle& bundle = *l.bundle;
    const QString peer = bundle.userId;

    // From the server asked, which is the server the link's server part names: anything else is not the link's person.
    const auto server = network::PlexusPeersStore::instance().byTag(asked.tag);
    const bool fromThatServer = network::peer::tagOf(peer) == asked.tag && server
                             && network::contact::serverPartIs(asked.linkServerFp, server->fingerprint);
    if (!fromThatServer) qWarning() << "Plexus: a contact link's answer from" << asked.alias << "names another server; not taken";
    bool verified = fromThatServer && network::peer::isRemote(peer) && !network::peer::isUnanswered(peer);
    if (verified) {
        try {
            const QByteArray serverKey = socketManager_->serverKeyOf(peer);
            DmHandshakeService::verifyBundle(serverKey, network::peer::userIdOf(peer).toUtf8(), bundle.dhPublicKey,
                                             bundle.signPublicKey, bundle.list, bundle.devices, bundle.timestampMs,
                                             bundle.serverSignature);
            verified = dmwire::bundleLogged(bundle, serverKey);
        } catch (const std::exception& e) {
            qWarning() << "Plexus: a contact link's keys from" << asked.alias << "do not verify:" << e.what();
            verified = false;
        }
    }

    const RemoteLinkOutcome outcome = network::contact::remoteLinkOutcome(true, verified, asked.linkIdentityFp,
                                                                          bundle.dhPublicKey, bundle.signPublicKey);
    if (outcome == RemoteLinkOutcome::Match) {
        if (linkBundles_.size() >= 4 && !linkBundles_.contains(peer)) linkBundles_.erase(linkBundles_.begin());
        linkBundles_.insert(peer, bundle);
        network::PlexusPeersStore::instance().noteName(peer, asked.name);
    }
    const bool match = outcome == RemoteLinkOutcome::Match;
    emit remoteLinkChecked(asked.name, asked.alias, int(outcome), verified ? peer : QString(),
                           match ? bundle.dhPublicKey : QByteArray(), match ? bundle.signPublicKey : QByteArray());
}

bool DmSessionController::openFromLink(const QString& peer) {
    const auto it = linkBundles_.constFind(peer);
    if (it == linkBundles_.constEnd()) return false;
    const dmwire::Bundle bundle = *it;
    linkBundles_.erase(it);
    setUpRemote(bundle);
    return true;
}

void DmSessionController::setUpUnanswered(const QString& name, const QString& alias) {
    const QString account = session_->dmAccountId();
    const auto server = network::PlexusPeersStore::instance().byAlias(alias);
    if (!server || account.isEmpty() || session_->dmMasterKey().isEmpty()) return;
    const QString peer = network::peer::unansweredKey(server->tag, name);
    if (peer.isEmpty()) return;
    network::PlexusPeersStore::instance().noteName(peer, name);

    // Written to already: that conversation.
    if (dmconv::exists(account, peer, ownUserId()) || pendingOutgoingDmRequests_.contains(peer)) {
        emit conversationOpenRequested(peer);
        emit remoteLookupDone(network::peer::shown(name, QString(), alias), dmwire::Lookup::Status::Found);
        return;
    }

    // Kept as a found one is: an agreement (so it is a conversation, after a restart too) and the waiting first
    // message (so it stays a request); no sessions, no keys, nothing that could ever go out.
    try {
        network::DmConversationState::store(account, peer, session_->dmMasterKey(), network::DmConversationState::State{});
        DmSessionStore::storePendingFirst(account, peer, session_->dmMasterKey(), {});
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not keep a conversation:" << e.what();
        return;
    }
    PendingOutgoingDmRequest pending;
    pending.remote = true;
    pendingOutgoingDmRequests_.insert(peer, pending);

    emit remoteNameLearned(peer, name);
    emit conversationUpsertRequested(peer, shownNameForUserId(peer), DmConversationsModel::SessionState::Pending, false);
    refreshVerifiedBadge(peer);
    emit conversationOpenRequested(peer);
    emit remoteLookupDone(network::peer::shown(name, QString(), alias), dmwire::Lookup::Status::Found);
}

bool DmSessionController::requestOutstanding(const QString& peer) {
    if (!pendingOutgoingDmRequests_.contains(peer)) restorePendingFirst(peer);
    const auto it = pendingOutgoingDmRequests_.constFind(peer);
    return it != pendingOutgoingDmRequests_.constEnd() && it->remote && it->firstSent;
}

bool DmSessionController::keepFirstHere(const QString& peer) {
    if (!network::peer::isUnanswered(peer) || !awaitingFirst(peer)) return false;
    const auto it = pendingOutgoingDmRequests_.find(peer);
    if (it == pendingOutgoingDmRequests_.end()) return false;

    // Kept as sent, as a found one's requests are once they went: the row stays a request after a restart too.
    try {
        DmSessionStore::storePendingFirst(session_->dmAccountId(), peer, session_->dmMasterKey(), {}, true);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not keep a first message:" << e.what();
        return false;
    }
    it->firstSent = true;
    emit remotePendingChanged(peer, true);
    return true;
}

void DmSessionController::takeRemotePendingElsewhere(const QString& peer, bool pending) {
    const QString account = session_->dmAccountId();
    if (!network::peer::isRemote(peer) || account.isEmpty() || session_->dmMasterKey().isEmpty()) return;

    if (!pendingOutgoingDmRequests_.contains(peer)) restorePendingFirst(peer);
    const plexusui::Elsewhere step = plexusui::pendingElsewhere(pending, network::peer::isUnanswered(peer),
                                                                pendingOutgoingDmRequests_.contains(peer),
                                                                DmSessionStore::existsAny(account, peer));
    if (step == plexusui::Elsewhere::Ignore) return;

    // Over on the other device: nothing outstanding here either.
    if (step == plexusui::Elsewhere::Clear) {
        pendingOutgoingDmRequests_.remove(peer);
        DmSessionStore::removePendingFirst(account, peer);
        if (dmconv::exists(account, peer, ownUserId()))
            emit conversationSessionStateChanged(peer, DmConversationsModel::SessionState::Active);
        return;
    }

    // Kept as the sending device keeps it once its request went: the conversation, and the request marked sent.
    try {
        if (!dmconv::exists(account, peer, ownUserId()))
            network::DmConversationState::store(account, peer, session_->dmMasterKey(), network::DmConversationState::State{});
        DmSessionStore::storePendingFirst(account, peer, session_->dmMasterKey(), {}, true);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not keep another device's request:" << e.what();
        return;
    }
    PendingOutgoingDmRequest p;
    p.remote = true;
    p.firstSent = true;
    pendingOutgoingDmRequests_.insert(peer, p);
    emit conversationUpsertRequested(peer, shownNameForUserId(peer), DmConversationsModel::SessionState::Pending, false);
    // A row made already (the sync log's copy of the first message may come first) is not changed by the upsert.
    emit conversationSessionStateChanged(peer, DmConversationsModel::SessionState::Pending);
    refreshVerifiedBadge(peer);
}

bool DmSessionController::reopenFirst(const QString& peer) {
    const QString account = session_->dmAccountId();
    if (!network::peer::isRemote(peer) || network::peer::isUnanswered(peer) || account.isEmpty()) return false;
    if (!pendingOutgoingDmRequests_.contains(peer)) restorePendingFirst(peer);
    const auto it = pendingOutgoingDmRequests_.find(peer);
    if (it == pendingOutgoingDmRequests_.end() || !it->remote || !it->firstSent) return false;

    // The device requests as they went, kept beside the "sent" mark, while their sessions are still held.
    bool sent = false;
    QHash<QString, PendingOutgoingDmRequest::RemotePart> parts;
    for (const DmSessionStore::FirstPart& p : DmSessionStore::loadPendingFirst(account, peer, session_->dmMasterKey(), &sent))
        if (DmSessionStore::exists(account, peer, p.deviceId))
            parts.insert(p.deviceId, { p.ephemeralPublicKey, p.spkKeyId, p.hasOpk, p.opkKeyId });
    if (!sent || parts.isEmpty()) return false;

    QList<DmSessionStore::FirstPart> kept;
    for (auto part = parts.constBegin(); part != parts.constEnd(); ++part)
        kept.append({ part.key(), part->ephemeralPublicKey, part->spkKeyId, part->hasOpk, part->opkKeyId });
    try {
        DmSessionStore::storePendingFirst(account, peer, session_->dmMasterKey(), kept, false, it->quiet);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not make a request wait for its first message again:" << e.what();
        return false;
    }
    it->firstSent = false;
    it->remoteParts = parts;
    return true;
}

void DmSessionController::setUpRemote(const dmwire::Bundle& bundle, bool quiet) {
    const QString peer = bundle.userId;
    const QString account = session_->dmAccountId();
    const QString name = network::PlexusPeersStore::instance().nameOf(peer);
    const QString alias = [&] {
        const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(peer));
        return server ? server->alias : QString();
    }();
    const auto friendDone = [&](dmwire::Lookup::Status status, const QString& who) {
        if (quiet) emit friendLookupDone(name, alias, who, int(status));
    };
    if (!network::peer::isRemote(peer) || account.isEmpty() || session_->dmMasterKey().isEmpty()) {
        friendDone(dmwire::Lookup::Status::Other, QString());
        return;
    }

    // Talked to already, or a request on its way: that conversation (a friend request goes in it, 17h).
    if (dmconv::exists(account, peer, ownUserId()) || pendingOutgoingDmRequests_.contains(peer)) {
        if (quiet) friendDone(dmwire::Lookup::Status::Found, peer);
        else emit conversationOpenRequested(peer);
        return;
    }

    const QByteArray serverKey = socketManager_->serverKeyOf(peer);
    const QString address = shownNameForUserId(peer);
    try {
        // Signed by their server (pinned by its fingerprint at home), and proven in its key log under the
        // head MessageController just checked against this device's and the home server's (decision 9).
        const DmHandshakeService::VerifiedBundle verified = DmHandshakeService::verifyBundle(
            serverKey, network::peer::userIdOf(peer).toUtf8(), bundle.dhPublicKey, bundle.signPublicKey, bundle.list,
            bundle.devices, bundle.timestampMs, bundle.serverSignature);
        if (!dmwire::bundleLogged(bundle, serverKey)) throw std::runtime_error("the bundle is not proven in its server's key log");

        const bool changed = network::DmPeerIdentityStore::check(account, peer, session_->dmMasterKey(), bundle.dhPublicKey,
                                                                 bundle.signPublicKey)
                             == network::DmPeerIdentityStore::Trust::Changed;
        if (!trustPeerIdentity(peer, bundle.dhPublicKey, bundle.signPublicKey)) {
            friendDone(dmwire::Lookup::Status::Other, QString());
            return;
        }
        if (changed) DmSessionStore::removeAll(account, peer);
        if (!keepList(peer, verified.list).accepted()) {
            friendDone(dmwire::Lookup::Status::Other, QString());
            return;
        }

        // One session per device of theirs, made now and stored: the first message goes through them with
        // the requests. Strangers' bundles carry no one-time prekeys.
        PendingOutgoingDmRequest pending;
        pending.remote = true;
        pending.quiet = quiet;
        for (const network::DmDeviceBundle& part : verified.devices) {
            const QString device = QString::fromLatin1(part.deviceId);
            DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
                session_->dmIdentity().dhPrivateKey, bundle.dhPublicKey, part.spkPublicKey, !part.opkPublicKey.isEmpty(),
                part.opkPublicKey, false, session_->dmDeviceId(), device);
            DmSessionStore::store(account, peer, device, session_->dmMasterKey(),
                                  crypto::DmRatchet::initiator(result.sessionKey, part.spkPublicKey));
            sodium_memzero(result.sessionKey.data(), static_cast<size_t>(result.sessionKey.size()));
            pending.remoteParts.insert(device, { result.ephemeralPublicKey, part.spkKeyId, !part.opkPublicKey.isEmpty(), part.opkKeyId });
        }
        if (pending.remoteParts.isEmpty()) throw std::runtime_error("no device of theirs can be reached");

        // Kept sealed beside the sessions: after a restart the first message still goes with the requests.
        QList<DmSessionStore::FirstPart> kept;
        for (auto part = pending.remoteParts.constBegin(); part != pending.remoteParts.constEnd(); ++part)
            kept.append({ part.key(), part->ephemeralPublicKey, part->spkKeyId, part->hasOpk, part->opkKeyId });
        DmSessionStore::storePendingFirst(account, peer, session_->dmMasterKey(), kept, false, quiet);

        pendingOutgoingDmRequests_.insert(peer, pending);
        handledAt_.insert(peer, verified.list.version);
        stale_.remove(peer);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: the keys of" << peer << "could not be used:" << e.what();
        if (quiet) friendDone(dmwire::Lookup::Status::Other, QString());
        else emit remoteLookupDone(address, dmwire::Lookup::Status::Other);
        return;
    }

    // One's other devices learn the name.
    if (!name.isEmpty()) emit remoteNameLearned(peer, name);

    // A friend request (17h): no row and nothing opened; the friend request itself is the first message.
    if (quiet) {
        friendDone(dmwire::Lookup::Status::Found, peer);
        return;
    }

    // Open, waiting for the first message: it goes with the request.
    emit conversationUpsertRequested(peer, address, DmConversationsModel::SessionState::Pending, false);
    refreshVerifiedBadge(peer);
    emit conversationOpenRequested(peer);
    emit remoteLookupDone(address, dmwire::Lookup::Status::Found);
}

bool DmSessionController::awaitingFirst(const QString& peer) {
    const auto it = pendingOutgoingDmRequests_.constFind(peer);
    if (it != pendingOutgoingDmRequests_.constEnd()) return it->remote && !it->firstSent;
    return restorePendingFirst(peer);
}

bool DmSessionController::restorePendingFirst(const QString& peer) {
    // Made ready before a restart: read back from where setUpRemote() kept it.
    // Someone here only for a friend request (17h).
    const QString account = session_->dmAccountId();
    if (!network::peer::isKey(peer) || account.isEmpty() || !DmSessionStore::pendingFirstExists(account, peer)) return false;

    PendingOutgoingDmRequest pending;
    pending.remote = true;
    bool sent = false;
    for (const DmSessionStore::FirstPart& p : DmSessionStore::loadPendingFirst(account, peer, session_->dmMasterKey(), &sent, &pending.quiet))
        if (DmSessionStore::exists(account, peer, p.deviceId))
            pending.remoteParts.insert(p.deviceId, { p.ephemeralPublicKey, p.spkKeyId, p.hasOpk, p.opkKeyId });

    // The requests went before the restart: waiting for the accept, which completes them.
    if (sent) {
        pending.firstSent = true;
        pending.remoteParts.clear();
        pendingOutgoingDmRequests_.insert(peer, pending);
        return false;
    }

    // An address nobody was found at (17g-2b): waiting for its first message, which stays here.
    if (network::peer::isUnanswered(peer)) {
        pending.remoteParts.clear();
        pendingOutgoingDmRequests_.insert(peer, pending);
        return true;
    }
    if (pending.remoteParts.isEmpty()) return false;
    pendingOutgoingDmRequests_.insert(peer, pending);
    return true;
}

bool DmSessionController::sendRemoteFirst(const QString& peer, const QJsonObject& first) {
    if (!pendingOutgoingDmRequests_.contains(peer)) restorePendingFirst(peer);
    const auto it = pendingOutgoingDmRequests_.find(peer);
    if (it == pendingOutgoingDmRequests_.end() || !it->remote || it->firstSent || first.isEmpty()) return false;

    // One request per device of theirs, each carrying the same first message (their server hands each device its key).
    // Committed only when every one went; otherwise everything stays as it was and the send fails.
    bool all = true;
    for (auto part = it->remoteParts.constBegin(); part != it->remoteParts.constEnd(); ++part)
        all = socketManager_->sendDmRequest(peer, part.key(), false, part->ephemeralPublicKey, part->spkKeyId, part->hasOpk,
                                            part->opkKeyId, false, false, first) && all;
    if (!all) {
        qWarning() << "Plexus: not every request to" << peer << "could go; the first message waits";
        return false;
    }

    // Sent, kept as sent (with the device requests, for a Retry of the first message, 17g-2b): an accept after a
    // restart still completes it, and the row stays a request till then.
    QList<DmSessionStore::FirstPart> kept;
    for (auto part = it->remoteParts.constBegin(); part != it->remoteParts.constEnd(); ++part)
        kept.append({ part.key(), part->ephemeralPublicKey, part->spkKeyId, part->hasOpk, part->opkKeyId });
    try {
        DmSessionStore::storePendingFirst(session_->dmAccountId(), peer, session_->dmMasterKey(), kept, true, it->quiet);
    } catch (const std::exception& e) {
        qWarning() << "Plexus: could not record that the request to" << peer << "went:" << e.what();
    }
    it->firstSent = true;
    it->remoteParts.clear();
    qInfo() << "DM: the request went to" << peer << "with its first message";

    // One's other devices keep it as "Request sent" (17g-2b); a friend request (17h) has no such row anywhere: they
    // take the conversation once it is accepted (adoptAcceptElsewhere()).
    if (network::peer::isRemote(peer) && !it->quiet) emit remotePendingChanged(peer, true);
    return true;
}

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

    // A friend's new conversation (17h): accepted unasked, its first message read once the session is made.
    const bool local = !network::peer::isRemote(from);
    if (isFriend(from) && !dmconv::exists(session_->dmAccountId(), from, ownUserId())) {
        qInfo() << "DM request from" << from << "(a friend) accepted unasked";
        acceptHeld(from);
        return;
    }

    // Shown under Requests at once, unless it may be a friend request (it carries a first message that can be read
    // before accepting) or "Only friends" holds: then its preview decides (settleHidden()).
    const bool readable = !held.first.isEmpty() && !held.hasOpk;
    const bool hidden = (local && !held.first.isEmpty()) || readable || (!local && onlyFriendsTest_ && onlyFriendsTest_());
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
        emit conversationUpsertRequested(from, shownNameForUserId(from), DmConversationsModel::SessionState::Held, held.ephemeral);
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

void DmSessionController::heldAcceptFailed(const QString& userId) {
    const auto it = pendingIncomingDmRequests_.constFind(userId);
    if (it == pendingIncomingDmRequests_.constEnd() || !it->fromHeld) return;

    // Still held, first message and all: its row says so, and Accept tries again.
    network::FirstContactStore::instance().setAcceptFailed(userId, true);
    emit conversationSessionStateChanged(userId, DmConversationsModel::SessionState::Held);
}

void DmSessionController::previewHeld(const QString& userId, const QByteArray& dhPublicKey) {
    const auto held = network::FirstContactStore::instance().heldFrom(userId);
    if (!held || held->first.isEmpty() || !held->preview.isEmpty()) return;

    // Made with a one-time prekey (strangers get none): not opened here, since that key is spent only on accepting.
    const QByteArray spkPriv = keyStore_->signedPrekeyPrivateKey(held->spkKeyId);
    if (spkPriv.isEmpty() || held->hasOpk) {
        settleHidden(userId, false);
        return;
    }

    dmwire::Request carried;
    carried.fromUserId = userId;
    carried.fromDeviceId = held->fromDeviceId;
    carried.toDeviceId = session_->dmDeviceId();
    carried.first = held->first;
    const std::optional<dmwire::Incoming> in = dmwire::firstOf(carried);
    if (!in) {
        settleHidden(userId, false);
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

        crypto::DmAddress from = here(userId);
        from.deviceId = held->fromDeviceId;
        crypto::DmAddress to = self();
        to.deviceId = session_->dmDeviceId();
        const auto open = [&](const QByteArray& messageKey) {
            try {
                QByteArray bodyKey = crypto::DmMessageCrypto::openKey(messageKey, in->key, from, to, in->timestampMs, in->header, in->body);
                plaintext = crypto::DmMessageCrypto::openBody(bodyKey, in->body, here(userId), self(), in->timestampMs);
                sodium_memzero(bodyKey.data(), static_cast<size_t>(bodyKey.size()));
                return true;
            } catch (const std::exception&) {
                return false;
            }
        };
        if (DmSessionStore::receive(preview, in->header, open, QDateTime::currentMSecsSinceEpoch()) == DmSessionStore::Opened::None)
            throw std::runtime_error("the first message does not open");
    } catch (const std::exception& e) {
        qWarning() << "DM: the first message of a request from" << userId << "could not be previewed:" << e.what();
        settleHidden(userId, false);
        return;
    }

    // Its text only: a marker (which nobody types) shows nothing. A friend request (17h) goes under Friends. Someone here
    // gets no preview: their first message is a friend request or nothing (settleHidden() drops any other).
    std::optional<utils::DmEnvelope::Opened> opened = utils::DmEnvelope::open(plaintext);
    sodium_memzero(plaintext.data(), static_cast<size_t>(plaintext.size()) * sizeof(QChar));
    const bool friendRequest = opened && [&] {
        bool accept = true;
        return utils::DmControl::parseFriend(opened->body, accept) && !accept;
    }();
    if (!opened || utils::DmControl::isMarker(opened->body) || !network::peer::isRemote(userId)) {
        if (opened) sodium_memzero(opened->body.data(), static_cast<size_t>(opened->body.size()) * sizeof(QChar));

        // Someone here (17h review L1): a first message that opened and is no friend request is not kept (no preview,
        // nothing read on accepting); the request stays an ordinary held one. One that could not be opened is kept, as
        // it may still be one.
        if (opened && !friendRequest && !network::peer::isRemote(userId)) {
            network::FirstContactStore::HeldRequest plain = *held;
            plain.first = QJsonObject();
            plain.preview.clear();
            plain.firstTooLarge = false;
            network::FirstContactStore::instance().hold(plain);
        }
        settleHidden(userId, friendRequest);
        return;
    }

    // Links and pictures stay hidden until it is accepted (board PlexusRequest): plain text, pictures as a word.
    const QString shown = dmwire::previewText(opened->body,
                                              QCoreApplication::translate("DmSessionController", "label.previewPicture"),
                                              QCoreApplication::translate("DmSessionController", "label.previewFile"),
                                              network::FirstContactStore::kMaxPreviewChars);
    network::FirstContactStore::instance().setPreview(userId, shown);
    emit heldPreviewChanged(userId, shown);
    sodium_memzero(opened->body.data(), static_cast<size_t>(opened->body.size()) * sizeof(QChar));
    settleHidden(userId, false);
}

void DmSessionController::settleHidden(const QString& userId, bool friendRequest) {
    auto& store = network::FirstContactStore::instance();
    const std::optional<network::FirstContactStore::HeldRequest> held = store.heldFrom(userId);
    if (!held) {
        hiddenHeld_.remove(userId);
        return;
    }
    const bool wasHidden = hiddenHeld_.remove(userId);
    const bool talking = dmconv::exists(session_->dmAccountId(), userId, ownUserId());

    // A friend request (17h): under Friends › Pending, never under Requests; a row shown for it goes (or, for a
    // conversation kept from before, is Active again).
    if (friendRequest) {
        if (!wasHidden) {
            if (talking) emit conversationSessionStateChanged(userId, DmConversationsModel::SessionState::Active);
            else emit conversationRemoved(userId);
        }
        emit friendRequestHeld(userId, held->receivedMs);
        return;
    }

    // "Only friends": anything else from a linked server goes without a word (declined from there is silent).
    if (network::peer::isRemote(userId) && onlyFriendsTest_ && onlyFriendsTest_() && !isFriend(userId)) {
        qInfo() << "DM request from" << userId << "dropped: only friends' requests come through";
        declineHeld(userId);
        return;
    }

    // Anything else held unseen is shown under Requests now, as it would have been at once.
    if (!wasHidden) return;
    emit conversationUpsertRequested(userId, shownNameForUserId(userId), DmConversationsModel::SessionState::Held, held->ephemeral);
    emit conversationSessionStateChanged(userId, DmConversationsModel::SessionState::Held);
    emit requestHeld(userId);
}

// --- Friends (17h) -------------------------------------------------------------------------------------------

bool DmSessionController::holdsRequestFrom(const QString& userId) {
    return network::FirstContactStore::instance().heldFrom(userId).has_value();
}

void DmSessionController::dropHeldQuietly(const QString& userId) {
    auto& store = network::FirstContactStore::instance();
    if (!store.heldFrom(userId)) return;

    // Nothing to the sender, from here or the server (Ignore); one's other devices drop theirs too.
    store.drop(userId);
    hiddenHeld_.remove(userId);
    if (ownControlSender_) ownControlSender_(utils::DmControl::encodeRequestAnswered(userId, false));
    afterDecline(userId);
}

void DmSessionController::startFriendRequest(const QString& userId, const QByteArray& linkFp) {
    const QString account = session_->dmAccountId();
    if (!network::peer::isUserId(userId) || userId == ownUserId() || account.isEmpty()) return;

    // Waiting for its first message already (an earlier try): it may go now.
    if (!pendingOutgoingDmRequests_.contains(userId)) restorePendingFirst(userId);
    if (const auto it = pendingOutgoingDmRequests_.constFind(userId); it != pendingOutgoingDmRequests_.constEnd()) {
        if (it->remote && !it->firstSent) emit friendFirstReady(userId);
        else emit friendFirstFailed(userId, QStringLiteral("PENDING"));
        return;
    }

    // A conversation already: the friend request goes in it (FriendsController sends it there).
    if (dmconv::exists(account, userId, ownUserId())) {
        emit friendFirstReady(userId);
        return;
    }

    friendFirst_.insert(userId);
    while (friendFirst_.size() > 64) friendFirst_.erase(friendFirst_.begin());
    if (!linkFp.isEmpty()) friendPins_.insert(userId, linkFp);
    else friendPins_.remove(userId);
    while (friendPins_.size() > 64) friendPins_.erase(friendPins_.begin());
    socketManager_->requestPrekeyBundle(userId);
}

void DmSessionController::setUpLocalFirst(const dmwire::Bundle& bundle, const DmHandshakeService::VerifiedBundle& verified) {
    const QString peer = bundle.userId;
    const QString account = session_->dmAccountId();

    // Written to meanwhile: the friend request goes in that conversation.
    if (dmconv::exists(account, peer, ownUserId()) || pendingOutgoingDmRequests_.contains(peer)) {
        emit friendFirstReady(peer);
        return;
    }

    try {
        // One session per device of theirs, made now and stored, as for a linked server's person: the friend request
        // goes through them with the requests. No one-time prekeys: their devices read it before accepting.
        PendingOutgoingDmRequest pending;
        pending.remote = true;
        pending.quiet = true;
        for (const network::DmDeviceBundle& part : verified.devices) {
            const QString device = QString::fromLatin1(part.deviceId);
            DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
                session_->dmIdentity().dhPrivateKey, bundle.dhPublicKey, part.spkPublicKey, false, QByteArray(), false,
                session_->dmDeviceId(), device);
            DmSessionStore::store(account, peer, device, session_->dmMasterKey(),
                                  crypto::DmRatchet::initiator(result.sessionKey, part.spkPublicKey));
            sodium_memzero(result.sessionKey.data(), static_cast<size_t>(result.sessionKey.size()));
            pending.remoteParts.insert(device, { result.ephemeralPublicKey, part.spkKeyId, false, 0 });
        }
        if (pending.remoteParts.isEmpty()) throw std::runtime_error("no device of theirs can be reached");

        QList<DmSessionStore::FirstPart> kept;
        for (auto part = pending.remoteParts.constBegin(); part != pending.remoteParts.constEnd(); ++part)
            kept.append({ part.key(), part->ephemeralPublicKey, part->spkKeyId, part->hasOpk, part->opkKeyId });
        DmSessionStore::storePendingFirst(account, peer, session_->dmMasterKey(), kept, false, true);

        pendingOutgoingDmRequests_.insert(peer, pending);
        handledAt_.insert(peer, verified.list.version);
        stale_.remove(peer);
    } catch (const std::exception& e) {
        qWarning() << "DM: a friend request to" << peer << "could not be set up:" << e.what();
        emit friendFirstFailed(peer, QStringLiteral("INVALID_BUNDLE"));
        return;
    }
    emit friendFirstReady(peer);
}

void DmSessionController::lookupRemoteForFriend(const QString& name, const QString& alias, const QByteArray& linkFp) {
    const auto server = network::PlexusPeersStore::instance().byAlias(alias);
    if (!server || session_->dmAccountId().isEmpty()) {
        emit friendLookupDone(name, alias, QString(), int(dmwire::Lookup::Status::NotLinked));
        return;
    }
    const QString key = server->tag + QLatin1Char('/') + name.toLower();
    friendLookups_.insert(key);
    while (friendLookups_.size() > 16) friendLookups_.erase(friendLookups_.begin());
    if (!linkFp.isEmpty()) friendPins_.insert(key, linkFp);
    else friendPins_.remove(key);
    while (friendPins_.size() > 64) friendPins_.erase(friendPins_.begin());
    askRemote(name, alias, QByteArray(), QByteArray());
}

} // namespace synapsys::controller
