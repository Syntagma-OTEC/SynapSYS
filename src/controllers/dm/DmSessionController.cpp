#include "DmSessionController.h"

#include <QDebug>
#include <QPointer>
#include <QScopeGuard>
#include <QStandardItem>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/network/DmHandshakeService.h"
#include "src/network/DmPeerIdentityStore.h"
#include "src/network/LocalVault.h"
#include "src/ui/components/dialogs/SafetyNumberDialog.h"
#include "src/ui/pages/Overlay.h"
#include "src/network/DmHistoryStore.h"
#include "src/network/DmSessionStore.h"
#include "src/controllers/AppLockController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/IDmKeyStore.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "ui_chatPage.h"

using synapsys::network::DmHandshakeService;
using synapsys::network::DmSessionStore;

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

    for (const QString& peer : DmSessionStore::peers(session_->dmAccountId())) {
        bool ephemeral = false;
        try {
            ephemeral = DmSessionStore::load(session_->dmAccountId(), peer, session_->dmMasterKey()).ephemeral();
        } catch (const std::exception& e) {
            qWarning() << "DM: not restoring the conversation with" << peer << "-" << e.what();
            continue;
        }

        emit conversationUpsertRequested(peer, shownNameForUserId(peer), DmConversationsModel::SessionState::Active, ephemeral);
        emit conversationVerifiedChanged(peer, verified.contains(peer));

        // Read ahead on another thread, so the first message or the first
        // open of a long history is not read, unsealed and parsed here.
        network::DmHistoryStore::prefetch(session_->dmAccountId(), peer, session_->dmMasterKey());
    }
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
    connect(messageController_, &MessageController::dmSessionEnded,
        this, &DmSessionController::onDmSessionEndNoticed);

    connect(ui_->dmConversationsView, &DmConversationsView::endSessionRequested,
        this, &DmSessionController::endDmSession);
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
    auto* dialog = new SafetyNumberDialog(peerName.isEmpty() ? userId : peerName, number, peer.verified);

    // Rejected means the user closed without deciding - leave the stored state
    // exactly as it was rather than rewriting it with itself. The key is read
    // again when the answer comes, so it is not held while the number is up.
    connect(dialog, &QDialog::accepted, this, [this, dialog, accountId, userId] {
        if (session_->dmAccountId() != accountId) return;
        try {
            network::DmPeerIdentityStore::setVerified(accountId, userId, session_->dmMasterKey(), dialog->verified());
        } catch (const std::exception& e) {
            qWarning() << "DM: could not record the verified state of" << userId << "-" << e.what();
            return;
        }
        emit conversationVerifiedChanged(userId, dialog->verified());
    });

    ui::Overlay::open(dialog, ui_->dmConversationsView);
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
    // The roster keeps its members by id: a lookup, not a walk over every row.
    const QString name = uiController_->getUsersTreeModel()->usernameOf(userId.toULongLong());
    return name.isEmpty() ? userId : name;
}

QString DmSessionController::shownNameForUserId(const QString& userId) const {
    // For what is only shown: lists, the bar above a conversation, its events.
    // Questions about who someone is name them by username, which nobody else can wear.
    const QString shown = uiController_->getUsersTreeModel()->shownNameOf(userId.toULongLong());
    return shown.isEmpty() ? usernameForUserId(userId) : shown;
}

void DmSessionController::requestStartDm(const QString& userId, const QString& username) {
    Q_UNUSED(username)

    if (DmSessionStore::exists(session_->dmAccountId(), userId) || pendingOutgoingDmRequests_.contains(userId)) {
        emit conversationOpenRequested(userId);
        return;
    }

    // Saved history by default; either person can ask to stop saving it later.
    startDmRequest(userId, false);
}

void DmSessionController::startDmRequest(const QString& targetUserId, bool ephemeral) {
    if (targetUserId.isEmpty() || targetUserId == QString::number(session_->user().userId())) return;

    if (DmSessionStore::exists(session_->dmAccountId(), targetUserId) || pendingOutgoingDmRequests_.contains(targetUserId)) {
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

void DmSessionController::onPrekeyBundleReceived(
    const QString& userId, const QByteArray& dhPublicKey,
    const QByteArray& signPublicKey, const QByteArray& spkPublicKey,
    const QByteArray& spkSignature, qint64 spkKeyId,
    bool hasOpk, const QByteArray& opkPublicKey, qint64 opkKeyId,
    qint64 timestampMs, const QByteArray& serverSignature)
{
    // Only for someone this side asked about: a bundle nobody asked for
    // would otherwise start a conversation on the server's say-so.
    if (!session_->hasPendingOutgoingDmMode(userId)) {
        qWarning() << "Ignoring a prekey bundle for" << userId << "that was not asked for";
        return;
    }

    QByteArray serverKey = socketManager_->currentServerIdentityKey();
    if (serverKey.isEmpty()) {
        qWarning() << "No pinned server key, refusing prekey bundle for" << userId;
        session_->clearPendingOutgoingDmMode(userId);
        emit conversationRemoved(userId);
        return;
    }

    bool ephemeral = session_->takePendingOutgoingDmMode(userId);

    try {
        DmHandshakeService::verifyBundle(
            serverKey, userId.toUtf8(),
            dhPublicKey, signPublicKey, spkPublicKey, spkSignature, spkKeyId,
            hasOpk, opkPublicKey, opkKeyId, timestampMs, serverSignature
        );

        if (!trustPeerIdentity(userId, dhPublicKey, signPublicKey)) {
            emit conversationRemoved(userId);
            return;
        }

        DmHandshakeService::HandshakeResult result = DmHandshakeService::initiateHandshake(
            session_->dmIdentity().dhPrivateKey, dhPublicKey, spkPublicKey, hasOpk, opkPublicKey, ephemeral
        );

        pendingOutgoingDmRequests_[userId] = { result.sessionKey, spkPublicKey, ephemeral };
        socketManager_->sendDmRequest(userId, result.ephemeralPublicKey, spkKeyId, hasOpk, opkKeyId, ephemeral);

        qInfo() << "DM request sent to" << userId;
    } catch (const std::exception& e) {
        qWarning() << "Failed to build DM request for" << userId << ":" << e.what();
        emit conversationRemoved(userId);
    }
}

void DmSessionController::onPrekeyBundleFailed(const QString& userId, const QString& error) {
    if (!session_->hasPendingOutgoingDmMode(userId)) return;

    session_->clearPendingOutgoingDmMode(userId);
    qWarning() << "Prekey bundle fetch failed for" << userId << ":" << error;
    emit conversationRemoved(userId);

    QString reason = (error == "RATE_LIMITED")
        ? QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.rateLimited")
        : QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.body");
    prompts_->warn(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestFailed.title"), reason);
}

void DmSessionController::onDmRequestReceived(
    const QString& fromUserId, const QByteArray& ephemeralPublicKey,
    qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool ephemeral)
{
    // A conversation starts with its history saved, and is switched later
    // if both want that. A request for anything else is not one this
    // client makes, and is declined unasked.
    if (ephemeral) {
        qInfo() << "DM request from" << fromUserId << "asked to start without history; declined";
        socketManager_->sendDmRequestReject(fromUserId);
        return;
    }

    // The same request again (the server sends what was not acknowledged once
    // more, after a drop): the one already held or answered is not asked
    // about twice. Its frame is still held, if the first one is.
    if (const auto held = pendingIncomingDmRequests_.find(fromUserId);
        held != pendingIncomingDmRequests_.end() && held->ephemeralPublicKey == ephemeralPublicKey) {
        const quint64 again = socketManager_->holdMailboxFrame();
        if (again != 0) {
            socketManager_->releaseMailboxFrame(held->mailboxToken == again ? 0 : held->mailboxToken);
            held->mailboxToken = again;
        }
        qInfo() << "DM request from" << fromUserId << "came again while held; not asked twice";
        return;
    }
    if (answeredRequests_.contains(ephemeralPublicKey)) {
        qInfo() << "DM request from" << fromUserId << "came again after it was answered; dropped";
        return;
    }

    // One from the same person that this one replaces is dealt with: its frame is let go.
    finishRequest(fromUserId);

    // Not acknowledged to the server until it is answered: a request lost to a crash while it waits is lost for good.
    PendingIncomingDmRequest pending = { ephemeralPublicKey, spkKeyId, hasOpk, opkKeyId, ephemeral, false };
    pending.mailboxToken = socketManager_->holdMailboxFrame();
    pendingIncomingDmRequests_[fromUserId] = pending;
    askAboutRequest(fromUserId, ephemeralPublicKey, session_->dmAccountId());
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
    if (DmSessionStore::exists(accountId, fromUserId)) {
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
            finishRequest(fromUserId);
            socketManager_->sendDmRequestReject(fromUserId);
            return;
        }
    }

    const bool accepted = prompts_->askAcceptDmRequest(displayName);
    if (AppLockController::isLocked()) {
        waitForUnlock();
        return;
    }

    if (!stillPending()) return;

    if (accepted) {
        // Only now is an identity answer for this person one that was asked for.
        pendingIncomingDmRequests_[fromUserId].accepted = true;
        socketManager_->requestDmIdentity(fromUserId);
    } else {
        finishRequest(fromUserId);
        socketManager_->sendDmRequestReject(fromUserId);
    }
}

void DmSessionController::onDmIdentityReceived(
    const QString& userId, const QByteArray& dhPublicKey,
    const QByteArray& signPublicKey, qint64 timestampMs, const QByteArray& serverSignature)
{
    // Only for a request the user accepted: while the question is still up (or
    // held behind the app lock) an answer is the server's own doing, and
    // would settle a conversation nobody agreed to.
    const auto asked = pendingIncomingDmRequests_.constFind(userId);
    if (asked == pendingIncomingDmRequests_.constEnd() || !asked->accepted) {
        qWarning() << "Ignoring an identity answer for" << userId << "that was not asked for";
        return;
    }

    QByteArray serverKey = socketManager_->currentServerIdentityKey();
    if (serverKey.isEmpty()) {
        qWarning() << "No pinned server key, refusing identity response for" << userId;
        finishRequest(userId);
        return;
    }

    const QByteArray payload = synapsys::network::dmIdentityTranscript(userId.toUtf8(), dhPublicKey, signPublicKey, timestampMs);
    if (crypto_sign_verify_detached(
            reinterpret_cast<const unsigned char*>(serverSignature.constData()),
            reinterpret_cast<const unsigned char*>(payload.constData()), payload.size(),
            reinterpret_cast<const unsigned char*>(serverKey.constData())
        ) != 0) {
        qWarning() << "Server signature invalid on identity response for" << userId;
        finishRequest(userId);
        return;
    }

    // The request this identity is for; trusting it can wait on the user.
    const QByteArray requestKey = pendingIncomingDmRequests_.value(userId).ephemeralPublicKey;
    if (!trustPeerIdentity(userId, dhPublicKey, signPublicKey)) {
        // Only if it is still the one this was for.
        if (pendingIncomingDmRequests_.value(userId).ephemeralPublicKey == requestKey)
            finishRequest(userId);
        return;
    }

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

    // Made with a key this device no longer holds: it can never be answered.
    // Said so, to both, rather than left waiting; the server gets this
    // device's keys in place of the old ones, so asking again works.
    const auto unanswerable = [&] {
        keyStore_->republishPrekeys();
        socketManager_->sendDmRequestReject(userId, QStringLiteral("KEYS"));
        prompts_->warn(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestUnanswerable.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.dmRequestUnanswerable.body").arg(usernameForUserId(userId)));
    };

    const QByteArray spkPriv = keyStore_->signedPrekeyPrivateKey(p.spkKeyId);
    if (spkPriv.isEmpty()) {
        qWarning() << "DM request from" << userId << "references unknown SPK id" << p.spkKeyId;
        unanswerable();
        return;
    }

    // A request answered once is not answered again: without a one-time
    // prekey it could be replayed word for word, and would be read again.
    if (!keyStore_->claimHandshake(p.spkKeyId, p.ephemeralPublicKey)) {
        qWarning() << "DM request from" << userId << "repeats one already answered; refused";
        return;
    }

    QByteArray opkPriv;
    if (p.hasOpk) {
        opkPriv = keyStore_->oneTimePrekeyPrivateKey(p.opkKeyId);
        if (opkPriv.isEmpty()) {
            qWarning() << "DM request from" << userId << "references unknown/consumed OPK id" << p.opkKeyId;
            unanswerable();
            return;
        }
    }

    try {
        // The mode is bound into the key: if the request was relayed with
        // another mode than it was sent with, nothing will ever decrypt.
        QByteArray sessionKey = DmHandshakeService::completeAsResponder(
            session_->dmIdentity().dhPrivateKey, spkPriv, opkPriv, dhPublicKey, p.ephemeralPublicKey, p.ephemeral
        );

        // Our signed prekey pair is our first ratchet key pair - it is what the
        // initiator addressed its opening message to.
        // In the mode asked for, from the first message, both directions:
        // the mode is in the key, so if the request said otherwise than it
        // was sent with, nothing at all will decrypt. Each message still
        // carries its sender's keep bit; see DmEnvelope.
        DmSessionStore::store(session_->dmAccountId(), userId, session_->dmMasterKey(), crypto::DmRatchet::responder(sessionKey, spkPriv), p.ephemeral);
        sodium_memzero(sessionKey.data(), sessionKey.size());

        if (p.hasOpk) {
            keyStore_->consumeOneTimePrekey(p.opkKeyId);
        }

        QString displayName = shownNameForUserId(userId);
        emit conversationUpsertRequested(userId, displayName, DmConversationsModel::SessionState::Active, p.ephemeral);
        refreshVerifiedBadge(userId);
        emit dmSessionEstablished(userId, p.ephemeral);

        socketManager_->sendDmRequestAccept(userId);

        qInfo() << "DM session established (responder) with" << userId;
    } catch (const std::exception& e) {
        qWarning() << "Failed to complete DM request from" << userId << ":" << e.what();
    }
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
    // Every DM is on this server until linked servers carry them.
    return { socketManager_->currentServerIdentityKey(), userId };
}

crypto::DmAddress DmSessionController::self() const {
    return here(QString::number(session_->user().userId()));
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
    finishRequest(userId);
}

void DmSessionController::onDmRequestAccepted(const QString& fromUserId) {
    if (!pendingOutgoingDmRequests_.contains(fromUserId)) return;

    PendingOutgoingDmRequest p = pendingOutgoingDmRequests_.take(fromUserId);

    try {
        DmSessionStore::store(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), crypto::DmRatchet::initiator(p.sessionKey, p.peerSpkPublicKey), p.ephemeral);
        sodium_memzero(p.sessionKey.data(), p.sessionKey.size());
        emit conversationSessionStateChanged(fromUserId, DmConversationsModel::SessionState::Active);
        emit dmSessionEstablished(fromUserId, p.ephemeral);

        qInfo() << "DM request accepted by" << fromUserId;
    } catch (const std::exception& e) {
        qWarning() << "Failed to persist accepted session with" << fromUserId << ":" << e.what();
    }
}

void DmSessionController::onDmRequestRejected(const QString& fromUserId, const QString& reason) {
    pendingOutgoingDmRequests_.remove(fromUserId);
    emit conversationDismissed(fromUserId);

    QString displayName = usernameForUserId(fromUserId);

    // Not declined: their device could not answer a request made with keys it no longer had.
    if (reason == QLatin1String("KEYS")) {
        prompts_->info(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestRetry.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.dmRequestRetry.body").arg(displayName));
        return;
    }

    prompts_->info(QCoreApplication::translate("DmSessionController", "messageBox.dmRequestDeclined.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.dmRequestDeclined.body").arg(displayName));
}

void DmSessionController::onDmSessionEndNoticed(const QString& fromUserId) {
    // The server's word alone ends nothing: the peer says so inside the
    // conversation, and that is what removes the session. If that marker
    // never comes, the session lingers until the peer starts a new one.
    if (DmSessionStore::exists(session_->dmAccountId(), fromUserId))
        qInfo() << "Server reports the DM session with" << fromUserId << "ended; waiting for the peer's own word";
}

void DmSessionController::onDmSessionEndedByPeer(const QString& fromUserId) {
    if (!DmSessionStore::exists(session_->dmAccountId(), fromUserId)) return;

    DmSessionStore::remove(session_->dmAccountId(), fromUserId);
    emit conversationRemoved(fromUserId);

    QString displayName = usernameForUserId(fromUserId);
    prompts_->info(
        QCoreApplication::translate("DmSessionController", "messageBox.dmSessionEnded.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.dmSessionEnded.body").arg(displayName)
    );
}

void DmSessionController::endDmSession(const QString& peerUserId) {
    if (peerUserId.isEmpty()) return;

    // Said to the peer inside the conversation first, while the ratchet is
    // still here to say it with; then the server is told to stop relaying.
    if (endMarkerSender_) endMarkerSender_(peerUserId);
    DmSessionStore::remove(session_->dmAccountId(), peerUserId);
    socketManager_->sendDmSessionEnd(peerUserId);
    emit conversationRemoved(peerUserId);
}

void DmSessionController::setEndMarkerSender(std::function<bool(const QString&)> sender) {
    endMarkerSender_ = std::move(sender);
}

void DmSessionController::clearPendingRequests() {
    for (auto& pending : pendingOutgoingDmRequests_)
        if (!pending.sessionKey.isEmpty())
            sodium_memzero(pending.sessionKey.data(), pending.sessionKey.size());

    pendingOutgoingDmRequests_.clear();
    pendingIncomingDmRequests_.clear();
}

} // namespace synapsys::controller