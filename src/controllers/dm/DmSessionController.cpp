#include "DmSessionController.h"

#include <QDebug>
#include <QStandardItem>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/network/DmHandshakeService.h"
#include "src/network/DmPeerIdentityStore.h"
#include "src/ui/components/dialogs/SafetyNumberDialog.h"
#include "src/ui/pages/Overlay.h"
#include "src/network/DmSessionStore.h"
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

    for (const QString& peer : DmSessionStore::peers(session_->dmAccountId())) {
        bool ephemeral = false;
        try {
            ephemeral = DmSessionStore::load(session_->dmAccountId(), peer, session_->dmMasterKey()).ephemeral();
        } catch (const std::exception& e) {
            qWarning() << "DM: not restoring the conversation with" << peer << "-" << e.what();
            continue;
        }

        emit conversationUpsertRequested(peer, shownNameForUserId(peer), DmConversationsModel::SessionState::Active, ephemeral);
        refreshVerifiedBadge(peer);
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
    if (!peer.isValid()) {
        // Nothing pinned yet: no keys have been exchanged with this person, so
        // there is no number for the two of you to compare.
        prompts_->warn(
            QCoreApplication::translate("DmSessionController", "messageBox.noSafetyNumber.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.noSafetyNumber.body"));
        return;
    }

    const QString number = network::DmPeerIdentityStore::safetyNumber(
        session_->dmIdentity().dhPublicKey, session_->dmIdentity().signPublicKey,
        peer.dhPublicKey, peer.signPublicKey);

    const QString peerName = usernameForUserId(userId);
    auto* dialog = new SafetyNumberDialog(peerName.isEmpty() ? userId : peerName, number, peer.verified);

    // Rejected means the user closed without deciding - leave the stored state
    // exactly as it was rather than rewriting it with itself. The key is read
    // again when the answer comes, so it is not held while the number is up.
    connect(dialog, &QDialog::accepted, this, [this, dialog, accountId, userId] {
        if (session_->dmAccountId() != accountId) return;
        network::DmPeerIdentityStore::setVerified(accountId, userId, session_->dmMasterKey(), dialog->verified());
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
}

QString DmSessionController::usernameForUserId(const QString& userId) const {
    auto* model = uiController_->getUsersTreeModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* userItem = category->child(row);
            if (userItem->data(UsersTreeModel::UserIdRole).toString() == userId)
                return userItem->data(UsersTreeModel::UsernameRole).toString();
        }
    }

    return userId;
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

    if (trust == Trust::Match) {
        network::DmPeerIdentityStore::noteName(accountId, userId, masterKey, name);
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
            if (session_->dmAccountId() != accountId || session_->dmMasterKey() != masterKey) return false;
        }

        network::DmPeerIdentityStore::pin(accountId, userId, masterKey, dhPublicKey, signPublicKey, name);
        qInfo() << "Pinned DM identity for" << userId
                << "- safety number"
                << network::DmPeerIdentityStore::safetyNumber(
                       session_->dmIdentity().dhPublicKey,
                       session_->dmIdentity().signPublicKey,
                       dhPublicKey, signPublicKey);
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
    // the login may have ended, or another account opened its vault.
    if (session_->dmAccountId() != accountId || session_->dmMasterKey() != masterKey) {
        qWarning() << "The account changed while the identity question was up; not pinning for" << userId;
        return false;
    }

    network::DmPeerIdentityStore::pin(accountId, userId, masterKey, dhPublicKey, signPublicKey, name);
    qWarning() << "DM identity change accepted for" << userId << "- new safety number"
               << network::DmPeerIdentityStore::safetyNumber(
                      session_->dmIdentity().dhPublicKey,
                      session_->dmIdentity().signPublicKey,
                      dhPublicKey, signPublicKey);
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

    pendingIncomingDmRequests_[fromUserId] = { ephemeralPublicKey, spkKeyId, hasOpk, opkKeyId, ephemeral };
    const QString accountId = session_->dmAccountId();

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

    QString displayName = usernameForUserId(fromUserId);

    // One conversation per person. Accepting a request while one is live
    // replaces it, and the server can send one in that person's name: so
    // it is asked about first, plainly, with No as the answer unless the
    // user says otherwise.
    if (DmSessionStore::exists(accountId, fromUserId)) {
        const bool replace = prompts_->confirm(
            QCoreApplication::translate("DmSessionController", "messageBox.dmRequestReplacesSession.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.dmRequestReplacesSession.body").arg(displayName));
        if (!stillPending()) return;
        if (!replace) {
            pendingIncomingDmRequests_.remove(fromUserId);
            socketManager_->sendDmRequestReject(fromUserId);
            return;
        }
    }

    const bool accepted = prompts_->askAcceptDmRequest(displayName);
    if (!stillPending()) return;

    if (accepted) {
        socketManager_->requestDmIdentity(fromUserId);
    } else {
        pendingIncomingDmRequests_.remove(fromUserId);
        socketManager_->sendDmRequestReject(fromUserId);
    }
}

void DmSessionController::onDmIdentityReceived(
    const QString& userId, const QByteArray& dhPublicKey,
    const QByteArray& signPublicKey, qint64 timestampMs, const QByteArray& serverSignature)
{
    if (!pendingIncomingDmRequests_.contains(userId)) return;

    QByteArray serverKey = socketManager_->currentServerIdentityKey();
    if (serverKey.isEmpty()) {
        qWarning() << "No pinned server key, refusing identity response for" << userId;
        pendingIncomingDmRequests_.remove(userId);
        return;
    }

    const QByteArray payload = synapsys::network::dmIdentityTranscript(userId.toUtf8(), dhPublicKey, signPublicKey, timestampMs);
    if (crypto_sign_verify_detached(
            reinterpret_cast<const unsigned char*>(serverSignature.constData()),
            reinterpret_cast<const unsigned char*>(payload.constData()), payload.size(),
            reinterpret_cast<const unsigned char*>(serverKey.constData())
        ) != 0) {
        qWarning() << "Server signature invalid on identity response for" << userId;
        pendingIncomingDmRequests_.remove(userId);
        return;
    }

    // The request this identity is for; trusting it can wait on the user.
    const QByteArray requestKey = pendingIncomingDmRequests_.value(userId).ephemeralPublicKey;
    if (!trustPeerIdentity(userId, dhPublicKey, signPublicKey)) {
        // Only if it is still the one this was for.
        if (pendingIncomingDmRequests_.value(userId).ephemeralPublicKey == requestKey)
            pendingIncomingDmRequests_.remove(userId);
        return;
    }

    // Gone, or replaced by a newer one, while the question was up.
    if (!pendingIncomingDmRequests_.contains(userId)
        || pendingIncomingDmRequests_.value(userId).ephemeralPublicKey != requestKey) {
        qInfo() << "DM request from" << userId << "changed while its identity was being checked; dropped";
        return;
    }

    PendingIncomingDmRequest p = pendingIncomingDmRequests_.take(userId);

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

void DmSessionController::onDmIdentityFailed(const QString& userId, const QString& error) {
    qWarning() << "DM identity fetch failed for" << userId << ":" << error;
    pendingIncomingDmRequests_.remove(userId);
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