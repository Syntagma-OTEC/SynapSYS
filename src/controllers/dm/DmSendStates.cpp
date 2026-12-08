#include "DmSendStates.h"
#include "DmMessageController.h"

#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>
#include <sodium.h>

#include "src/crypto/SecretWipe.h"
#include "src/session/ClientSession.h"
#include "src/controllers/core/UiController.h"
#include "src/controllers/plexus/PlexusUi.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/store/dm/DmConversations.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"

namespace DmControl = synapsys::utils::DmControl;

namespace synapsys::controller {

DmSendStates::DmSendStates(DmMessageController& owner) : owner_(owner) {
    // Written a moment after a change; an address nobody was found at moves along its lifecycle hourly and
    // whenever the linked servers change.
    save_ = new QTimer(this);
    save_->setSingleShot(true);
    save_->setInterval(1000);
    connect(save_, &QTimer::timeout, this, &DmSendStates::save);
    unansweredTick_ = new QTimer(this);
    unansweredTick_->setInterval(60 * 60 * 1000);
    connect(unansweredTick_, &QTimer::timeout, this, &DmSendStates::tickUnanswered);
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, this, &DmSendStates::tickUnanswered);
}

QString DmSendStates::path(const QString& accountId) {
    return network::AccountFiles::accountFile(QStringLiteral("dm_sends_"), accountId);
}

void DmSendStates::load() {
    const QString account = owner_.session_->dmAccountId();
    if (account.isEmpty() || owner_.session_->dmMasterKey().isEmpty() || account == account_) return;
    states_.clear();
    firstSendIds_.clear();
    account_ = account;

    const QString file = path(account);
    if (!file.isEmpty() && QFile::exists(file)) {
        try {
            QByteArray plain = network::SealedFiles::open(owner_.session_->dmMasterKey(), network::SealedFiles::readJson(file));
            const QJsonArray list = QJsonDocument::fromJson(plain).object().value("sends").toArray();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
            states_.fromJson(list);
            for (const auto& [id, e] : states_.all())
                if (e.first) firstSendIds_.insert(e.peer, id);
        } catch (const std::exception& e) {
            qWarning() << "DM: the kept send states do not open:" << e.what();
        }
    }
    unansweredTick_->start();
    tickUnanswered();
}

void DmSendStates::forget() {
    if (save_->isActive()) {
        save_->stop();
        save();
    }
    unansweredTick_->stop();
    states_.clear();
    firstSendIds_.clear();
    account_.clear();
    for (auto it = remoteTexts_.begin(); it != remoteTexts_.end(); ++it) synapsys::crypto::wipeOwned(it.value());
    remoteTexts_.clear();
    autoResent_.clear();
}

void DmSendStates::save() {
    const QString account = owner_.session_->dmAccountId();
    if (account.isEmpty() || account != account_ || owner_.session_->dmMasterKey().isEmpty()) return;
    const QString file = path(account);
    if (file.isEmpty()) return;

    // Only messages a conversation keeps on disk: what keeps nothing leaves no trace of its sends either.
    const QByteArray& key = owner_.session_->dmMasterKey();
    const QJsonArray list = states_.toJson([&](const QString& peer) {
        return dmconv::state(account, peer, key).keepOutgoing;
    });
    try {
        QByteArray plain = QJsonDocument(QJsonObject{ { "sends", list } }).toJson(QJsonDocument::Compact);
        QJsonObject sealed = network::SealedFiles::seal(key, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        sealed["v"] = 1;
        network::SealedFiles::writeJsonAtomically(file, sealed);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not keep the send states:" << e.what();
    }
}

void DmSendStates::tickUnanswered() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const auto& [sendId, e] : states_.all()) {
        if (!network::peer::isUnanswered(e.peer) || e.state != dmwire::SendState::Queued) continue;
        const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(e.peer));
        const dmwire::SendState next = plexusui::unansweredState(e.state, server && server->linked && server->up, e.sentMs, now);
        if (next != e.state) note(sendId, next);
    }
}

void DmSendStates::refuseHere(const QString& peer, const QString& carries, bool edit) {
    // Nobody was found: nothing leaves. What a found pending conversation's server answers at once to an edit or
    // a later message (NO_DM_SESSION, before an accept) is what this one shows; controls show nothing either way.
    if (carries.isEmpty()) return;
    const QString sendId = dmwire::newSendId();
    states_.sent(sendId, peer, carries, edit);
    note(sendId, dmwire::SendState::Refused, QStringLiteral("NO_DM_SESSION"));
}

void DmSendStates::queueFirst(const QString& sendId, const QString& peer, const QString& messageId, bool edit) {
    states_.sent(sendId, peer, messageId, edit);
    states_.markFirst(sendId);
    note(sendId, dmwire::SendState::Queued);
    if (firstSendIds_.size() >= 256) firstSendIds_.clear();
    firstSendIds_.insert(peer, sendId);
}

void DmSendStates::keepText(const QString& messageId, const QString& body) {
    if (messageId.isEmpty()) return;
    if (remoteTexts_.size() >= 64) remoteTexts_.clear();
    remoteTexts_.insert(messageId, body);
}

void DmSendStates::show(const QString& peerUserId) {
    if (peerUserId.isEmpty() || peerUserId != owner_.session_->currentDmPeerId()) return;
    for (const dmwire::SendStates::Entry& e : states_.messagesTo(peerUserId))
        owner_.uiController_->getMessageModel()->setSendState(e.messageId, static_cast<int>(e.state));
}

bool DmSendStates::retry(const QString& peerUserId, const QString& messageId) {
    if (!network::peer::isRemote(peerUserId) || messageId.isEmpty() || owner_.isClosed(peerUserId)) return false;
    const std::optional<dmwire::SendStates::Entry> e = states_.entryOfMessage(peerUserId, messageId);
    if (!e || (e->state != dmwire::SendState::Refused && e->state != dmwire::SendState::Expired)) return false;

    // A refusal no second try can mend (a file this server cannot push, or one their server never takes): no Retry.
    if (e->state == dmwire::SendState::Refused && !plexuspeople::retryHelps(e->error)) return false;

    // An address nobody was found at: its first message queued again, as a found one's request would go again;
    // anything later is answered here as before. Nothing leaves.
    if (network::peer::isUnanswered(peerUserId)) {
        if (!e->first) {
            refuseHere(peerUserId, messageId, e->edit);
            return true;
        }
        queueFirst(dmwire::newSendId(), peerUserId, messageId, e->edit);
        tickUnanswered();
        return true;
    }

    // The words as this side keeps them: the open conversation's row.
    // (Or, for one not open now, the words kept from its send, for the resend after DEVICES_CHANGED.)
    UiMessageModel* model = owner_.uiController_->getMessageModel();
    const int row = peerUserId == owner_.session_->currentDmPeerId() ? model->rowForMessageId(messageId) : -1;
    const QString text = row >= 0 ? model->messages().at(row).content() : remoteTexts_.value(messageId);
    if (text.isEmpty() || DmControl::isMarker(text)) return false;

    // A refused edit goes again as an edit of the same message, never as a new message under its id.
    if (e->edit) {
        owner_.sendDmMessageEdit(peerUserId, messageId, text);
        return true;
    }

    // A first message goes with its requests again, while they are not answered.
    if (e->first) owner_.firsts_->reopenFirst(peerUserId);

    // The same message id, a new send id (transmit() makes one); the receiver keeps one copy.
    if (!owner_.sealAndSend(peerUserId, text, QDateTime::currentMSecsSinceEpoch(), DmMessageController::OutgoingKind::Message, messageId))
        return false;
    model->setSendState(messageId, static_cast<int>(dmwire::SendState::Queued));
    emit changed(peerUserId, messageId, static_cast<int>(dmwire::SendState::Queued));
    qInfo() << "Plexus: a send to" << peerUserId << "was tried again";
    return true;
}

void DmSendStates::forgetPeer(const QString& peerUserId) {
    // A canceled request: no state line, no unanswered lifecycle, no Retry for anything sent to them.
    states_.forgetPeer(peerUserId);
    if (!account_.isEmpty()) save_->start();
}

void DmSendStates::onSendQueued(const QString& sendId) {
    note(sendId, dmwire::SendState::Queued);
}

void DmSendStates::onSendRefused(const QString& sendId, const QString& error) {
    note(sendId, dmwire::SendState::Refused, error);
}

void DmSendStates::onPlexusRefused(const QString& peerUserId, const QString& code) {
    // The requests' refusals name no send: the first message they carried, while it is only queued, and only for
    // what is final for it. RATE_LIMITED, PEER_UNREACHABLE, TIMED_OUT and the like keep it queued ("waiting").
    static const QStringList finalCodes = { QStringLiteral("NOT_FOUND"), QStringLiteral("NO_DM_SESSION"), QStringLiteral("NOT_LINKED"),
                                       QStringLiteral("KEY_CHANGED"), QStringLiteral("NOT_SUPPORTED"),
                                       QStringLiteral("MESSAGE_TOO_LONG"), QStringLiteral("INVALID_FORMAT") };
    const QString sendId = firstSendIds_.value(peerUserId);
    if (sendId.isEmpty() || !finalCodes.contains(code) || states_.stateOf(sendId) != dmwire::SendState::Queued) return;
    note(sendId, dmwire::SendState::Refused, code, QString(), false);
}

void DmSendStates::onPlexusStatus(const dmwire::Status& status) {
    // A refusal is said in the log here; the conversation's state line shows it, with Retry.
    if (status.state == dmwire::SendState::Refused)
        qInfo() << "Plexus: a send to" << status.peer << "was refused:" << (status.error.isEmpty() ? QStringLiteral("-") : status.error);
    note(status.sendId, status.state, status.error, status.peer);

    // Their devices are not the ones the sessions here cover (a device of theirs this side has no session with, as
    // after a new request): looked at again, as a local DEVICES_CHANGED is, so a Retry seals for every one of them.
    // Never for a closed conversation or an address nobody was found at. Sent once more by itself (as a local
    // DEVICES_CHANGED is), so the first message after a new acceptance does not show "Not sent"; a second refusal stays.
    if (status.state == dmwire::SendState::Refused && status.error == QLatin1String("DEVICES_CHANGED")) {
        const std::optional<dmwire::SendStates::Entry> e = states_.entry(status.sendId);
        const QString peer = e && !e->peer.isEmpty() ? e->peer : status.peer;
        if (peer.isEmpty() || owner_.isClosed(peer) || network::peer::isUnanswered(peer)) return;
        owner_.sessions_->invalidateSessions(peer);
        owner_.sessions_->prepareSessions(peer);

        if (e && !e->messageId.isEmpty() && plexuspeople::resendOnce(autoResent_.contains(e->messageId))) {
            if (autoResent_.size() >= 1024) autoResent_.clear();
            autoResent_.insert(e->messageId);
            retry(peer, e->messageId);
        }
    }
}

void DmSendStates::note(const QString& sendId, dmwire::SendState state, const QString& error, const QString& peer, bool named) {
    // The home server's error word, as parseStatus() takes one: anything else is no word at all.
    if (!states_.apply(sendId, state, dmwire::errorWord(error), peer, named)) return;
    if (!account_.isEmpty()) save_->start();

    const std::optional<dmwire::SendStates::Entry> e = states_.entry(sendId);
    if (!e) return;
    if (!e->messageId.isEmpty() && e->peer == owner_.session_->currentDmPeerId())
        owner_.uiController_->getMessageModel()->setSendState(e->messageId, static_cast<int>(e->state));
    emit changed(e->peer, e->messageId, static_cast<int>(e->state));
}

}
