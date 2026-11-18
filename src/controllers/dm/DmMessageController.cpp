#include "DmMessageController.h"
#include "src/model/Expressions.h"

#include <QCoreApplication>
#include <algorithm>
#include <QGuiApplication>
#include <QDateTime>
#include <QFile>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QStandardItem>
#include <QTimer>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/network/FirstContactStore.h"
#include "src/network/AccountKeys.h"
#include "src/network/DeviceIdentity.h"
#include "src/network/DeviceList.h"
#include "src/network/DmSessionStore.h"
#include "src/network/DmHistoryStore.h"
#include "src/controllers/AppLockController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/DmConversations.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/controllers/dm/PlexusUi.h"
#include "src/network/LocalVault.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/utils/DmEnvelope.h"
#include "src/utils/DmMessageCrypto.h"
#include "src/model/Message.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/MessageMarkup.h"

using synapsys::model::Message;
using synapsys::network::DmSessionStore;
using synapsys::network::DmHistoryStore;
using synapsys::network::DmConversationState;
using synapsys::network::DeviceList;
using synapsys::crypto::DmMessageCrypto;
namespace DmControl = synapsys::utils::DmControl;
namespace DmEnvelope = synapsys::utils::DmEnvelope;

namespace synapsys::controller {

namespace {
    /** @brief Overwrites a string's characters, then empties it. */
    void wipeText(QString& text) {
        if (text.isEmpty()) return;
        text.detach();
        sodium_memzero(text.data(), static_cast<size_t>(text.size()) * sizeof(QChar));
        text.clear();
    }

    /** @brief Overwrites key material, then empties it. */
    void wipeKey(QByteArray& key) {
        if (key.isEmpty()) return;
        key.detach();
        sodium_memzero(key.data(), static_cast<size_t>(key.size()));
        key.clear();
    }
}

DmMessageController::DmMessageController(
    session::ClientSession* session,
    MessageController*      messageController,
    UiController*           uiController,
    network::SocketManager* socketManager,
    ui::IUserPrompts*       prompts,
    QObject*                parent
)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      uiController_(uiController),
      socketManager_(socketManager),
      prompts_(prompts)
{
    Q_ASSERT(session_);
    Q_ASSERT(messageController_);
    Q_ASSERT(uiController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(prompts_);

    // Send states to linked servers' people (17g-2b): written a moment after a change; an address nobody was found
    // at moves along its lifecycle hourly and whenever the linked servers change.
    sendStatesSave_ = new QTimer(this);
    sendStatesSave_->setSingleShot(true);
    sendStatesSave_->setInterval(1000);
    connect(sendStatesSave_, &QTimer::timeout, this, &DmMessageController::saveSendStates);
    unansweredTick_ = new QTimer(this);
    unansweredTick_->setInterval(60 * 60 * 1000);
    connect(unansweredTick_, &QTimer::timeout, this, &DmMessageController::tickUnanswered);
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, this, &DmMessageController::tickUnanswered);

    // A message waits for its sessions only so long; checked once a second while any waits.
    waitTimer_ = new QTimer(this);
    waitTimer_->setInterval(1000);
    connect(waitTimer_, &QTimer::timeout, this, [this] {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QList<Outgoing> late;
        bool askOwn = false;
        for (auto it = waiting_.begin(); it != waiting_.end();) {
            if (now - it->sinceMs < kWaitMs) {
                ++it;
                continue;
            }

            // One's own devices are told what was answered here, however long that takes: waits on, asked again.
            if (it->kind == OutgoingKind::Own && now - it->firstMs < kOwnWaitMs) {
                it->sinceMs = now;
                askOwn = true;
                ++it;
                continue;
            }
            late.append(*it);
            it = waiting_.erase(it);
        }
        if (askOwn) askOwnSessions();
        for (auto it = recent_.begin(); it != recent_.end();) {
            if (now - it->sinceMs >= kRecentMs) {
                wipe(*it);
                it = recent_.erase(it);
            } else {
                ++it;
            }
        }
        if (waiting_.isEmpty() && recent_.isEmpty()) waitTimer_->stop();

        // Waited out while this device was not linked: said so, not that a device was out of reach.
        const QString why = linked_ && linked_() ? QString() : QStringLiteral("DEVICE_NOT_LINKED");
        for (Outgoing& out : late) fail(out, why);
    });
}

void DmMessageController::connectSignals() {
    connect(messageController_, &MessageController::dmMessageReceived,
        this, &DmMessageController::onDmMessageReceived);
    connect(messageController_, &MessageController::dmMessageRejected, this,
            [this](const QString& toUserId, const QString& reason) { onDmMessageRejected(toUserId, reason); });
    connect(messageController_, &MessageController::dmSendAnswered, this, &DmMessageController::onSendAnswered);

    // Answers come on the connection the sends went on, or not at all: forgotten once what that
    // connection delivered before it dropped is handled, answers among it.
    connect(socketManager_, &network::SocketManager::connectionFramesHandled, this, [this] { answers_.clear(); });

    // A refusal with no answer magic of its own (a self-addressed send among them) comes as MAGIC_ERROR.
    connect(messageController_, &MessageController::deviceRefusal, this, [this](const QString& code, const QJsonObject& obj) {
        if ((code == QLatin1String("DEVICES_CHANGED") || code == QLatin1String("NO_DEVICES"))
            && !obj.contains("toDeviceId") && obj.contains("toUserId"))
            onDmMessageRejected(obj.value("toUserId").toString(), code);
    });
}

void DmMessageController::setSessionHooks(std::function<bool(const QString&)> ready, std::function<void(const QString&)> prepare,
                                          std::function<void(const QString&)> invalidate) {
    sessionsReady_ = std::move(ready);
    prepareSessions_ = std::move(prepare);
    invalidateSessions_ = std::move(invalidate);
}

void DmMessageController::setRemoteFirstHooks(std::function<bool(const QString&)> awaiting,
                                              std::function<bool(const QString&, const QJsonObject&)> sendFirst) {
    awaitingFirst_ = std::move(awaiting);
    sendFirst_ = std::move(sendFirst);
}

void DmMessageController::setFirstMessageHooks(std::function<bool(const QString&)> keepHere, std::function<bool(const QString&)> reopen) {
    keepFirstHere_ = std::move(keepHere);
    reopenFirst_ = std::move(reopen);
}

QString DmMessageController::sendStatesPath(const QString& accountId) {
    return network::LocalVault::accountFile(QStringLiteral("dm_sends_"), accountId);
}

void DmMessageController::loadSendStates() {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || session_->dmMasterKey().isEmpty() || account == sendStatesAccount_) return;
    sendStates_.clear();
    firstSendIds_.clear();
    sendStatesAccount_ = account;

    const QString path = sendStatesPath(account);
    if (!path.isEmpty() && QFile::exists(path)) {
        try {
            QByteArray plain = network::LocalVault::open(session_->dmMasterKey(), network::LocalVault::readJson(path));
            const QJsonArray list = QJsonDocument::fromJson(plain).object().value("sends").toArray();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
            sendStates_.fromJson(list);
            for (const auto& [id, e] : sendStates_.all())
                if (e.first) firstSendIds_.insert(e.peer, id);
        } catch (const std::exception& e) {
            qWarning() << "DM: the kept send states do not open:" << e.what();
        }
    }
    unansweredTick_->start();
    tickUnanswered();
}

void DmMessageController::forgetSendStates() {
    if (sendStatesSave_->isActive()) {
        sendStatesSave_->stop();
        saveSendStates();
    }
    unansweredTick_->stop();
    sendStates_.clear();
    firstSendIds_.clear();
    sendStatesAccount_.clear();
    for (auto it = remoteTexts_.begin(); it != remoteTexts_.end(); ++it) wipeText(it.value());
    remoteTexts_.clear();
    autoResent_.clear();
}

void DmMessageController::saveSendStates() {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || account != sendStatesAccount_ || session_->dmMasterKey().isEmpty()) return;
    const QString path = sendStatesPath(account);
    if (path.isEmpty()) return;

    // Only messages a conversation keeps on disk: what keeps nothing leaves no trace of its sends either.
    const QByteArray& key = session_->dmMasterKey();
    const QJsonArray list = sendStates_.toJson([&](const QString& peer) {
        return dmconv::state(account, peer, key).keepOutgoing;
    });
    try {
        QByteArray plain = QJsonDocument(QJsonObject{ { "sends", list } }).toJson(QJsonDocument::Compact);
        QJsonObject sealed = network::LocalVault::seal(key, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        sealed["v"] = 1;
        network::LocalVault::writeJsonAtomically(path, sealed);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not keep the send states:" << e.what();
    }
}

void DmMessageController::tickUnanswered() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const auto& [sendId, e] : sendStates_.all()) {
        if (!network::peer::isUnanswered(e.peer) || e.state != dmwire::SendState::Queued) continue;
        const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(e.peer));
        const dmwire::SendState next = plexusui::unansweredState(e.state, server && server->linked && server->up, e.sentMs, now);
        if (next != e.state) noteSendState(sendId, next);
    }
}

void DmMessageController::keepUnansweredHere(const Outgoing& out) {
    // Nobody was found: nothing leaves. What a found pending conversation's server answers at once to an edit or
    // a later message (NO_DM_SESSION, before an accept) is what this one shows; controls show nothing either way.
    const QString carries = !out.editOf.isEmpty() ? out.editOf : out.kind == OutgoingKind::Message ? out.messageId : QString();
    if (carries.isEmpty()) return;
    const QString sendId = dmwire::newSendId();
    sendStates_.sent(sendId, out.peer, carries, !out.editOf.isEmpty());
    noteSendState(sendId, dmwire::SendState::Refused, QStringLiteral("NO_DM_SESSION"));
}

void DmMessageController::showSendStates(const QString& peerUserId) {
    if (peerUserId.isEmpty() || peerUserId != session_->currentDmPeerId()) return;
    for (const dmwire::SendStates::Entry& e : sendStates_.messagesTo(peerUserId))
        uiController_->getMessageModel()->setSendState(e.messageId, static_cast<int>(e.state));
}

bool DmMessageController::retrySend(const QString& peerUserId, const QString& messageId) {
    if (!network::peer::isRemote(peerUserId) || messageId.isEmpty() || isClosed(peerUserId)) return false;
    const std::optional<dmwire::SendStates::Entry> e = sendStates_.entryOfMessage(peerUserId, messageId);
    if (!e || (e->state != dmwire::SendState::Refused && e->state != dmwire::SendState::Expired)) return false;

    // A refusal no second try can mend (a file this server cannot push, or one their server never takes): no Retry.
    if (e->state == dmwire::SendState::Refused && !plexuspeople::retryHelps(e->error)) return false;

    // An address nobody was found at: its first message queued again, as a found one's request would go again;
    // anything later is answered here as before. Nothing leaves.
    if (network::peer::isUnanswered(peerUserId)) {
        const QString sendId = dmwire::newSendId();
        sendStates_.sent(sendId, peerUserId, messageId, e->edit);
        if (e->first) {
            sendStates_.markFirst(sendId);
            firstSendIds_.insert(peerUserId, sendId);
            noteSendState(sendId, dmwire::SendState::Queued);
            tickUnanswered();
        } else {
            noteSendState(sendId, dmwire::SendState::Refused, QStringLiteral("NO_DM_SESSION"));
        }
        return true;
    }

    // The words as this side keeps them: the open conversation's row.
    // (Or, for one not open now, the words kept from its send, for the resend after DEVICES_CHANGED.)
    UiMessageModel* model = uiController_->getMessageModel();
    const int row = peerUserId == session_->currentDmPeerId() ? model->rowForMessageId(messageId) : -1;
    const QString text = row >= 0 ? model->messages().at(row).content() : remoteTexts_.value(messageId);
    if (text.isEmpty() || DmControl::isMarker(text)) return false;

    // A refused edit goes again as an edit of the same message, never as a new message under its id.
    if (e->edit) {
        sendDmMessageEdit(peerUserId, messageId, text);
        return true;
    }

    // A first message goes with its requests again, while they are not answered.
    if (e->first && reopenFirst_) reopenFirst_(peerUserId);

    // The same message id, a new send id (transmit() makes one); the receiver keeps one copy.
    if (!sealAndSend(peerUserId, text, QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Message, messageId)) return false;
    model->setSendState(messageId, static_cast<int>(dmwire::SendState::Queued));
    emit sendStateChanged(peerUserId, messageId, static_cast<int>(dmwire::SendState::Queued));
    qInfo() << "Plexus: a send to" << peerUserId << "was tried again";
    return true;
}

void DmMessageController::onSendQueued(const QString& sendId) {
    noteSendState(sendId, dmwire::SendState::Queued);
}

void DmMessageController::onSendRefused(const QString& sendId, const QString& error) {
    noteSendState(sendId, dmwire::SendState::Refused, error);
}

void DmMessageController::onPlexusRefused(const QString& peerUserId, const QString& code) {
    // The requests' refusals name no send: the first message they carried, while it is only queued, and only for
    // what is final for it. RATE_LIMITED, PEER_UNREACHABLE, TIMED_OUT and the like keep it queued ("waiting").
    static const QStringList finalCodes = { QStringLiteral("NOT_FOUND"), QStringLiteral("NO_DM_SESSION"), QStringLiteral("NOT_LINKED"),
                                       QStringLiteral("KEY_CHANGED"), QStringLiteral("NOT_SUPPORTED"),
                                       QStringLiteral("MESSAGE_TOO_LONG"), QStringLiteral("INVALID_FORMAT") };
    const QString sendId = firstSendIds_.value(peerUserId);
    if (sendId.isEmpty() || !finalCodes.contains(code) || sendStates_.stateOf(sendId) != dmwire::SendState::Queued) return;
    noteSendState(sendId, dmwire::SendState::Refused, code, QString(), false);
}

void DmMessageController::onPlexusStatus(const dmwire::Status& status) {
    // A refusal is said in the log here; the conversation's state line (17g-2b) shows it, with Retry.
    if (status.state == dmwire::SendState::Refused)
        qInfo() << "Plexus: a send to" << status.peer << "was refused:" << (status.error.isEmpty() ? QStringLiteral("-") : status.error);
    noteSendState(status.sendId, status.state, status.error, status.peer);

    // Their devices are not the ones the sessions here cover (a device of theirs this side has no session with, as
    // after a new request): looked at again, as a local DEVICES_CHANGED is, so a Retry seals for every one of them.
    // Never for a closed conversation or an address nobody was found at. Sent once more by itself (as a local
    // DEVICES_CHANGED is), so the first message after a new acceptance does not show "Not sent"; a second refusal stays.
    if (status.state == dmwire::SendState::Refused && status.error == QLatin1String("DEVICES_CHANGED")) {
        const std::optional<dmwire::SendStates::Entry> e = sendStates_.entry(status.sendId);
        const QString peer = e && !e->peer.isEmpty() ? e->peer : status.peer;
        if (peer.isEmpty() || isClosed(peer) || network::peer::isUnanswered(peer) || !invalidateSessions_ || !prepareSessions_) return;
        invalidateSessions_(peer);
        prepareSessions_(peer);

        if (e && !e->messageId.isEmpty() && plexuspeople::resendOnce(autoResent_.contains(e->messageId))) {
            if (autoResent_.size() >= 1024) autoResent_.clear();
            autoResent_.insert(e->messageId);
            retrySend(peer, e->messageId);
        }
    }
}

void DmMessageController::noteSendState(const QString& sendId, dmwire::SendState state, const QString& error, const QString& peer,
                                        bool named) {
    // The home server's error word, as parseStatus() takes one: anything else is no word at all.
    if (!sendStates_.apply(sendId, state, dmwire::errorWord(error), peer, named)) return;
    if (!sendStatesAccount_.isEmpty()) sendStatesSave_->start();

    const std::optional<dmwire::SendStates::Entry> e = sendStates_.entry(sendId);
    if (!e) return;
    if (!e->messageId.isEmpty() && e->peer == session_->currentDmPeerId())
        uiController_->getMessageModel()->setSendState(e->messageId, static_cast<int>(e->state));
    emit sendStateChanged(e->peer, e->messageId, static_cast<int>(e->state));
}

void DmMessageController::setDeviceHooks(std::function<bool()> linked, std::function<void(const QString&, const QString&)> reset) {
    linked_ = std::move(linked);
    resetSession_ = std::move(reset);
}

QString DmMessageController::ownUserId() const {
    return QString::number(session_->user().userId());
}

QString DmMessageController::usernameForUserId(const QString& userId) const {
    // Someone on a linked server: "name@alias" as their server last told it (17g-2).
    if (network::peer::isRemote(userId)) return network::PlexusPeersStore::instance().shownName(userId);
    // The roster keeps its members by id: a lookup, not a walk over every row.
    const QString name = uiController_->getUsersTreeModel()->usernameOf(userId.toULongLong());
    return name.isEmpty() ? userId : name;
}

QString DmMessageController::shownNameForUserId(const QString& userId) const {
    // Someone on a linked server: "name@alias" as their server last told it (17g-2).
    if (network::peer::isRemote(userId)) return network::PlexusPeersStore::instance().shownName(userId);
    // For what is only shown: lists, the bar above a conversation, its events.
    // Questions about who someone is name them by username, which nobody else can wear.
    const QString shown = uiController_->getUsersTreeModel()->shownNameOf(userId.toULongLong());
    return shown.isEmpty() ? usernameForUserId(userId) : shown;
}

QString DmMessageController::previewOf(const QString& plaintext) const {
    return MessageDocument::plainExcerpt(plaintext, [this](quint64 id) {
        return uiController_->getMessageModel()->nameForUserId(id);
    }, 60, [this](quint64 id) { return uiController_->getMessageModel()->nameForChannelId(id); });
}

bool DmMessageController::isEphemeral(const QString& peerUserId) const {
    if (!dmconv::exists(session_->dmAccountId(), peerUserId, ownUserId())) return false;
    return !dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).keepOutgoing;
}

bool DmMessageController::mayFetchPreviews(const QString& peerUserId) const {
    // Fails closed, as an export does: ephemeral either way, no conversation
    // stored yet, or one that cannot be read, and nothing is fetched.
    if (session_->dmAccountId().isEmpty() || !dmconv::exists(session_->dmAccountId(), peerUserId, ownUserId())) return false;
    bool readable = true;
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), &readable);
    return readable && !state.ephemeral();
}

// --- Events ---

plexuspeople::NeutralWords DmMessageController::neutralWords() {
    auto tr = [](const char* key) { return QCoreApplication::translate("DmMessageController", key); };
    return { tr("label.remoteSticker"), tr("label.remoteMention"), tr("label.remoteChannel"), tr("label.remoteRole") };
}

QString DmMessageController::eventText(Event event, bool byMe, const QString& peerName) {
    auto tr = [](const char* key) { return QCoreApplication::translate("DmMessageController", key); };

    switch (event) {
        case Event::SessionEphemeral: return tr("label.ephemeralSessionDivider");
        case Event::HistoryOff:       return tr("label.historyOffDivider");
        case Event::HistoryOn:        return tr("label.historyOnDivider");
        case Event::RequestedOff:     return byMe ? tr("label.historyOffRequestedByMe").arg(peerName)
                                                  : tr("label.historyOffRequestedByPeer").arg(peerName);
        case Event::RequestedOn:      return byMe ? tr("label.historyOnRequestedByMe").arg(peerName)
                                                  : tr("label.historyOnRequestedByPeer").arg(peerName);
        case Event::DeclinedOff:      return byMe ? tr("label.historyChangeDeclinedByMe")
                                                  : tr("label.historyOffDeclinedByPeer").arg(peerName);
        case Event::DeclinedOn:       return byMe ? tr("label.historyChangeDeclinedByMe")
                                                  : tr("label.historyOnDeclinedByPeer").arg(peerName);
        case Event::Exported:         return byMe ? tr("label.exportedByMe")
                                                  : tr("label.exportedByPeer").arg(peerName);
        case Event::PeerKeeps:        return tr("label.peerKeepsHistory").arg(peerName);
        case Event::PeerKeepsNothing: return tr("label.peerKeepsNothing").arg(peerName);
        case Event::Pinned:           return byMe ? tr("label.pinnedByMe") : tr("label.pinnedByPeer").arg(peerName);
        case Event::Call:             return callLineText(QString(), byMe, peerName);
        case Event::DeviceAdded:      return tr("label.deviceAddedByPeer").arg(peerName);
        case Event::DeviceRemoved:    return tr("label.deviceRemovedByPeer").arg(peerName);
        case Event::VerifiedByLink:   return tr("label.verifiedByContactLink").arg(peerName);
        case Event::ServerKeyChanged: return tr("label.serverKeyChangedLine").arg(peerName);
        case Event::PeerForgotten:    return tr("label.peerForgottenLine").arg(peerName);
        case Event::ServerBlocked:    return tr("label.serverBlockedLine").arg(peerName);
        case Event::LinkKeyOld:       return tr("label.linkKeyOldLine").arg(peerName);
        case Event::None:             break;
    }
    return {};
}

QString DmMessageController::eventName(Event event) {
    switch (event) {
        case Event::HistoryOff:    return QStringLiteral("historyOff");
        case Event::HistoryOn:     return QStringLiteral("historyOn");
        case Event::Exported:      return QStringLiteral("exported");
        case Event::Pinned:        return QStringLiteral("pinned");
        case Event::Call:          return QStringLiteral("call");
        case Event::DeviceAdded:   return QStringLiteral("deviceAdded");
        case Event::DeviceRemoved: return QStringLiteral("deviceRemoved");
        case Event::VerifiedByLink: return QStringLiteral("verifiedLink");
        case Event::ServerKeyChanged: return QStringLiteral("serverKeyChanged");
        case Event::PeerForgotten: return QStringLiteral("peerForgotten");
        case Event::ServerBlocked: return QStringLiteral("serverBlocked");
        case Event::LinkKeyOld:    return QStringLiteral("linkKeyOld");
        default:                   return {};
    }
}

QString DmMessageController::deviceChangeOf(Event event) {
    if (event == Event::DeviceAdded) return QStringLiteral("added");
    if (event == Event::DeviceRemoved) return QStringLiteral("removed");
    return {};
}

DmMessageController::Event DmMessageController::eventFromName(const QString& name) {
    if (name == QLatin1String("historyOff"))    return Event::HistoryOff;
    if (name == QLatin1String("historyOn"))     return Event::HistoryOn;
    if (name == QLatin1String("exported"))      return Event::Exported;
    if (name == QLatin1String("pinned"))        return Event::Pinned;
    if (name == QLatin1String("call"))          return Event::Call;
    if (name == QLatin1String("deviceAdded"))   return Event::DeviceAdded;
    if (name == QLatin1String("deviceRemoved")) return Event::DeviceRemoved;
    if (name == QLatin1String("verifiedLink"))  return Event::VerifiedByLink;
    if (name == QLatin1String("serverKeyChanged")) return Event::ServerKeyChanged;
    if (name == QLatin1String("peerForgotten")) return Event::PeerForgotten;
    if (name == QLatin1String("serverBlocked")) return Event::ServerBlocked;
    if (name == QLatin1String("linkKeyOld"))    return Event::LinkKeyOld;
    return Event::SessionEphemeral;
}

Message DmMessageController::divider(const QString& text, const QDateTime& when) {
    // Unique even for two events in one millisecond: the list finds rows by id.
    static quint64 serial = 0;
    Message m(QString(), text, when);
    m.setId(QStringLiteral("divider-%1-%2").arg(when.toMSecsSinceEpoch()).arg(++serial));
    return m;
}

crypto::DmAddress DmMessageController::here(const QString& userId) const {
    // Where the person is: their server's key and their id there (17f), for someone here or on a linked server.
    return { socketManager_->serverKeyOf(userId), network::peer::userIdOf(userId) };
}

crypto::DmAddress DmMessageController::self() const {
    return here(ownUserId());
}

void DmMessageController::recordEvent(const QString& peerUserId, Event event, bool byMe, bool toDisk, const QString& target) {
    const QDateTime now = QDateTime::currentDateTime();
    const QString ownUserId = QString::number(session_->user().userId());
    // A server's key change names the server (its alias, in target), not the person.
    const QString text = event == Event::Call ? callLineText(target, byMe, shownNameForUserId(peerUserId))
                       : event == Event::ServerKeyChanged ? eventText(event, byMe, target)
                                                          : eventText(event, byMe, shownNameForUserId(peerUserId));

    // A notice of a pin leads to what was pinned; a call's line carries how it went; a device line, which way.
    auto shown = [&] {
        Message m = divider(text, now);
        if (!target.isEmpty() && event != Event::ServerKeyChanged)
            m.setKind(event == Event::Call ? QStringLiteral("call") : QStringLiteral("pin"), target);
        if (const QString change = deviceChangeOf(event); !change.isEmpty()) m.setKind(QStringLiteral("device"), change);
        return m;
    };

    if (toDisk && !eventName(event).isEmpty()) {
        DmHistoryStore::MessageRecord record;
        record.fromUserId  = byMe ? ownUserId : peerUserId;
        record.toUserId    = byMe ? peerUserId : ownUserId;
        record.timestampMs = now.toMSecsSinceEpoch();
        record.event       = eventName(event);
        record.plaintext   = target;
        DmHistoryStore::appendMessage(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), record);
    } else {
        session_->appendEphemeralMessage(peerUserId, shown());
    }

    if (peerUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->addMessage(shown());
}

void DmMessageController::recordVerifiedByLink(const QString& peerUserId) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Kept as the conversation keeps its messages, as the device lines are.
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
    recordEvent(peerUserId, Event::VerifiedByLink, true, state.keepOutgoing && state.keepIncoming);
}

void DmMessageController::recordServerKeyChanged(const QString& peerUserId, const QString& alias) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Kept as the conversation keeps its messages, as the device lines are.
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
    recordEvent(peerUserId, Event::ServerKeyChanged, false, state.keepOutgoing && state.keepIncoming, alias);
}

void DmMessageController::forgetSendsTo(const QString& peerUserId) {
    // A canceled request (17g-3b): no state line, no unanswered lifecycle, no Retry for anything sent to them.
    sendStates_.forgetPeer(peerUserId);
    if (!sendStatesAccount_.isEmpty()) sendStatesSave_->start();
}

void DmMessageController::recordLinkKeyOld(const QString& peerUserId) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Kept as the conversation keeps its messages, after the server's key line.
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
    recordEvent(peerUserId, Event::LinkKeyOld, false, state.keepOutgoing && state.keepIncoming);
}

void DmMessageController::recordClosedByServer(const QString& peerUserId, bool forgotten) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Kept as the conversation keeps its messages, as the other event lines are; said before it is forgotten here.
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
    recordEvent(peerUserId, forgotten ? Event::PeerForgotten : Event::ServerBlocked, false, state.keepOutgoing && state.keepIncoming);
}

void DmMessageController::recordDeviceChange(const QString& peerUserId, bool added, bool removed) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Kept as the conversation keeps its messages: only when both sides keep them.
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
    const bool keep = state.keepOutgoing && state.keepIncoming;
    if (added) recordEvent(peerUserId, Event::DeviceAdded, false, keep);
    if (removed) recordEvent(peerUserId, Event::DeviceRemoved, false, keep);
}

bool DmMessageController::sendDmPin(const QString& peerUserId, const QString& messageId, bool pin) {
    if (peerUserId.isEmpty() || messageId.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    if (!sealAndSend(peerUserId, DmControl::encodePin(messageId, pin), QDateTime::currentMSecsSinceEpoch())) {
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
        return false;
    }

    applyPin(peerUserId, messageId, pin, ownUserId());
    return true;
}

bool DmMessageController::applyPin(const QString& peerUserId, const QString& messageId, bool pin, const QString& byUserId) {
    if (session_->dmAccountId().isEmpty() || messageId.isEmpty()) return false;

    const QDateTime now = QDateTime::currentDateTime();
    const qint64 at = pin ? now.toMSecsSinceEpoch() : 0;

    // Where the message is kept: the history file, or only this session.
    bool changed = false;
    bool onDisk = false;
    try {
        changed = DmHistoryStore::setPinned(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), messageId, at, byUserId);
        onDisk = changed;
    } catch (const std::exception& e) {
        qWarning() << "Could not record a DM pin:" << e.what();
    }

    if (!changed) {
        session_->updateEphemeralMessage(peerUserId, messageId, [&](Message& m) {
            if (m.deleted() || m.pinned() == pin) return;
            m.setPinned(pin ? now : QDateTime(), network::peer::numericId(byUserId));
            changed = true;
        });
    }

    if (!changed) return false;

    const bool byMe = byUserId == QString::number(session_->user().userId());
    if (pin) recordEvent(peerUserId, Event::Pinned, byMe, onDisk, messageId);
    if (peerUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->setPinned(messageId, pin ? now : QDateTime(), network::peer::numericId(byUserId));
    emit pinsChanged(peerUserId);
    return true;
}

bool DmMessageController::applyReaction(const QString& peerUserId, const QString& messageId, const QString& key,
                                        bool on, quint64 byUserId) {
    namespace ex = synapsys::model::expressions;
    if (session_->dmAccountId().isEmpty() || messageId.isEmpty() || byUserId == 0 || !ex::isReactionKey(key)) return false;

    bool changed = false, found = false;
    try {
        changed = DmHistoryStore::setReaction(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), messageId, key,
                                              byUserId, on, ex::kMaxReactionsPerMessage, &found);
    } catch (const std::exception& e) {
        qWarning() << "Could not record a DM reaction:" << e.what();
    }

    if (!found) {
        session_->updateEphemeralMessage(peerUserId, messageId, [&](Message& m) {
            if (m.deleted()) return;
            const bool known = std::any_of(m.reactions().cbegin(), m.reactions().cend(),
                                           [&key](const synapsys::model::Reaction& r) { return r.key == key; });
            if (on && !known && m.reactions().size() >= ex::kMaxReactionsPerMessage) return;
            changed = m.setReaction(key, byUserId, on);
        });
    }

    if (!changed) return false;

    if (peerUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->setReaction(messageId, key, byUserId, on);
    return true;
}

bool DmMessageController::sendDmReaction(const QString& peerUserId, const QString& messageId, const QString& key, bool on) {
    if (peerUserId.isEmpty() || messageId.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    const quint64 me = static_cast<quint64>(session_->user().userId());

    // Here first, so one kind too many is never sent at all.
    if (!applyReaction(peerUserId, messageId, key, on, me)) return false;

    if (!sealAndSend(peerUserId, DmControl::encodeReaction(messageId, key, on), QDateTime::currentMSecsSinceEpoch())) {
        applyReaction(peerUserId, messageId, key, !on, me);   // taken back: the other side never heard of it
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
        return false;
    }

    return true;
}

// --- Calls ---

QString DmMessageController::callLineText(const QString& outcome, bool byMe, const QString& peerName) {
    auto tr = [](const char* key) { return QCoreApplication::translate("DmMessageController", key); };
    if (outcome.startsWith(QLatin1String("ended:"))) {
        const qint64 seconds = outcome.mid(6).toLongLong();
        return seconds < 60 ? tr("label.callLineShort") : tr("label.callLineMinutes").arg(seconds / 60);
    }
    if (outcome == QLatin1String("missed")) return tr("label.callLineMissed").arg(peerName);
    if (outcome == QLatin1String("declined")) return byMe ? tr("label.callLineDeclinedByMe").arg(peerName)
                                                          : tr("label.callLineDeclinedByPeer").arg(peerName);
    if (outcome == QLatin1String("noanswer")) return tr("label.callLineNoAnswer").arg(peerName);

    // A ring from a linked server's person this server could not take (17g-4b): their server named, as it was then.
    if (outcome.startsWith(QLatin1String("unavailable:"))) {
        const QString server = outcome.mid(12).left(64);
        return tr("label.callLineUnavailable").arg(server.isEmpty() ? QCoreApplication::translate("DmCallController", "label.callTheirServer")
                                                                    : server);
    }
    return tr("label.callLine");
}

bool DmMessageController::sendCallSignal(const QString& peerUserId, const QJsonObject& signal) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return false;
    return sealAndSend(peerUserId, DmControl::encodeCall(signal), QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Call);
}

bool DmMessageController::sendFriendMarker(const QString& peerUserId, const QString& marker) {
    if (!network::peer::isKey(peerUserId) || network::peer::isUnanswered(peerUserId) || peerUserId == ownUserId()
        || session_->dmAccountId().isEmpty())
        return false;

    // Only the friend and presence markers (17h), as call signals: nothing in the conversation, a word in the log
    // if it could not go. A friend request may be a request's first message (sealAndSend lets that one through).
    QString state;
    qint64 until = 0;
    if (!DmControl::isFriendMarker(marker) && !DmControl::parsePresence(marker, state, until)) return false;
    return sealAndSend(peerUserId, marker, QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Call);
}

int DmMessageController::sentWithin(qint64 nowMs, qint64 windowMs) const {
    return static_cast<int>(std::count_if(recentSends_.cbegin(), recentSends_.cend(),
                                          [&](qint64 at) { return at <= nowMs && nowMs - at < windowMs; }));
}

bool DmMessageController::sendVerifyCall(const QString& peerUserId, const QString& nonce) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    // As a call signal: nothing in the conversation, a word in the log if it could not go.
    QString check;
    const QString marker = DmControl::encodeVerifyCall(nonce);
    if (!DmControl::parseVerifyCall(marker, check)) return false;
    return sealAndSend(peerUserId, marker, QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Call);
}

bool DmMessageController::sendPeerHead(const QString& peerUserId, const QString& payload) {
    if (!network::peer::isRemote(peerUserId) || network::peer::isUnanswered(peerUserId) || session_->dmAccountId().isEmpty()) return false;

    // As a call signal, like the log head: nothing in the conversation.
    QString check;
    const QString marker = DmControl::encodePeerHead(payload);
    if (!DmControl::parsePeerHead(marker, check)) return false;
    return sealAndSend(peerUserId, marker, QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Call);
}

bool DmMessageController::sendLogHead(const QString& peerUserId, const QString& payload) {
    if (peerUserId.isEmpty() || peerUserId == ownUserId() || session_->dmAccountId().isEmpty()) return false;

    // As a call signal: nothing in the conversation, a word in the log if it could not go.
    QString check;
    const QString marker = DmControl::encodeLogHead(payload);
    if (!DmControl::parseLogHead(marker, check)) return false;
    return sealAndSend(peerUserId, marker, QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Call);
}

void DmMessageController::recordCall(const QString& peerUserId, const QString& outcome, bool byMe) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Kept as the conversation keeps its messages: only when both sides keep them.
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
    recordEvent(peerUserId, Event::Call, byMe, state.keepOutgoing && state.keepIncoming, outcome);

    // A missed call shows in the list as anything new does.
    const QString line = callLineText(outcome, byMe, shownNameForUserId(peerUserId));
    const bool missed = outcome == QLatin1String("missed") || outcome.startsWith(QLatin1String("unavailable:"));
    emit lastMessagePreviewChanged(peerUserId, line, missed && peerUserId != session_->currentDmPeerId());
}

// --- Sending ---

bool DmMessageController::ready(const QString& userId) const {
    return linked_ && linked_() && sessionsReady_ && sessionsReady_(userId);
}

QList<DmMessageController::Target> DmMessageController::targetsOf(const QString& peer, const DeviceList& ownList,
                                                                  const DeviceList& peerList) const {
    const QString account = session_->dmAccountId();
    const QString own = ownUserId();

    QList<Target> targets;
    if (peer != own)
        for (const QString& d : dmwire::targets(DmSessionStore::devices(account, peer), peerList.ids)) targets.append({ peer, d, false });
    for (const QString& d : dmwire::targets(DmSessionStore::devices(account, own), ownList.ids, session_->dmDeviceId()))
        targets.append({ own, d, true });
    return targets;
}

bool DmMessageController::canSend(const QString& peer) const {
    const QString account = session_->dmAccountId();
    const QByteArray& masterKey = session_->dmMasterKey();
    const QString own = ownUserId();

    // Without the lists, transmit() says why nothing can go.
    const std::optional<DeviceList> ownList = DeviceList::cached(account, own, masterKey);
    const std::optional<DeviceList> peerList = peer == own ? ownList : DeviceList::cached(account, peer, masterKey);
    if (!ownList || !peerList) return true;

    // To one's own devices, with none of them reached yet: not to nobody.
    if (peer == own && ownDevicesUnreached(*ownList)) return false;

    for (const Target& t : targetsOf(peer, *ownList, *peerList)) {
        try {
            const DmSessionStore::Session s = DmSessionStore::load(account, t.user, t.device, masterKey);
            const bool viaAlternate = s.alternate.isValid() && !s.alternate.sendChainKey.isEmpty();
            if (s.ratchet.sendChainKey.isEmpty() && !viaAlternate) return false;
        } catch (const std::exception&) {
            // A session that does not open: transmit() fails the message on it.
            return true;
        }
    }
    return true;
}

bool DmMessageController::ownDevicesUnreached(const DeviceList& ownList) const {
    const QString account = session_->dmAccountId();
    const QString ownDevice = session_->dmDeviceId();

    const bool others = std::any_of(ownList.ids.cbegin(), ownList.ids.cend(), [&ownDevice](const QString& id) { return id != ownDevice; });
    return others && dmwire::targets(DmSessionStore::devices(account, ownUserId()), ownList.ids, ownDevice).isEmpty();
}

void DmMessageController::askOwnSessions() {
    if (!linked_ || !linked_() || !prepareSessions_) return;
    if (ownAsked_.isValid() && ownAsked_.elapsed() < kWaitMs / 2) return;

    // Known, and some device reached: a session that cannot send yet waits for that device's first message.
    const QString own = ownUserId();
    const std::optional<DeviceList> ownList = DeviceList::cached(session_->dmAccountId(), own, session_->dmMasterKey());
    if (ready(own) && ownList && !ownDevicesUnreached(*ownList)) return;

    // Set up from a bundle without that device: fetched again, which has its keys once it put them up.
    ownAsked_.start();
    if (ready(own) && invalidateSessions_) invalidateSessions_(own);
    prepareSessions_(own);
}

void DmMessageController::wipe(Outgoing& out) {
    wipeText(out.sealedText);
}

void DmMessageController::clearPending() {
    for (Outgoing& out : waiting_) wipe(out);
    for (Outgoing& out : recent_) wipe(out);
    waiting_.clear();
    recent_.clear();
    emptyControlWanted_.clear();
    ownAsked_.invalidate();
    waitTimer_->stop();
}

bool DmMessageController::deliver(Outgoing out) {
    // Never for an address nobody was found at (callers keep those here first); a safety net only.
    if (network::peer::isUnanswered(out.peer)) {
        wipe(out);
        return false;
    }
    const QString own = ownUserId();
    out.sinceMs = QDateTime::currentMSecsSinceEpoch();
    if (out.firstMs == 0) out.firstMs = out.sinceMs;

    // In the order written: one behind another that waits waits too. A session that
    // cannot send yet (it has heard nothing) waits for the other side's first message.
    const bool queued = std::any_of(waiting_.cbegin(), waiting_.cend(), [&out](const Outgoing& w) { return w.peer == out.peer; });
    if (!queued && ready(own) && (out.peer == own || ready(out.peer)) && canSend(out.peer)) {
        try {
            transmit(out);
        } catch (const std::exception& e) {
            qWarning() << "DM: could not seal a message to" << out.peer << "-" << e.what();
            wipe(out);
            return false;
        }
        recent_.append(out);
        waitTimer_->start();
        return true;
    }

    // Sessions with some device are still to be set up: asked for, and waited on. Not
    // before this device is linked; onDeviceLinked() asks then.
    if (linked_ && linked_()) {
        if (out.peer != own && !ready(out.peer) && prepareSessions_) prepareSessions_(out.peer);
        if (!ready(own) && prepareSessions_) prepareSessions_(own);
        else if (out.peer == own) askOwnSessions();
    }
    waiting_.append(out);
    waitTimer_->start();
    return true;
}

void DmMessageController::transmit(Outgoing& out) {
    const QString account = session_->dmAccountId();
    const QByteArray& masterKey = session_->dmMasterKey();
    const QString own = ownUserId();
    const QString ownDevice = session_->dmDeviceId();
    const bool toSelf = out.peer == own;

    const std::optional<DeviceList> ownList = DeviceList::cached(account, own, masterKey);
    const std::optional<DeviceList> peerList = toSelf ? ownList : DeviceList::cached(account, out.peer, masterKey);
    if (!ownList || !peerList) throw std::runtime_error("no device list is held");

    // Every device of theirs a session is held with, and every other device of one's own.
    const QList<Target> targets = targetsOf(out.peer, *ownList, *peerList);
    const qsizetype theirs = std::count_if(targets.cbegin(), targets.cend(), [](const Target& t) { return !t.own; });

    // Nobody else to tell, for one's own devices; for a person, not one device to reach.
    if (toSelf && targets.isEmpty()) return;
    if (!toSelf && theirs == 0) throw std::runtime_error("no device of theirs can be reached");

    QByteArray bodyKey;
    const auto wipeBodyKey = qScopeGuard([&bodyKey] { wipeKey(bodyKey); });
    const DmMessageCrypto::Encrypted body = DmMessageCrypto::sealBody(out.sealedText, self(), here(out.peer), out.timestampMs, bodyKey);

    crypto::DmAddress from = self();
    from.deviceId = ownDevice;

    QJsonArray keys;
    for (const Target& t : targets) {
        DmSessionStore::Session session = DmSessionStore::load(account, t.user, t.device, masterKey);

        // A responder that has heard nothing yet cannot send; after a collision the initiator kept
        // aside can, and the other side still reads it with its own alternate.
        const bool viaAlternate = session.ratchet.sendChainKey.isEmpty() && session.alternate.isValid()
                               && !session.alternate.sendChainKey.isEmpty();
        crypto::DmRatchet::Header header;
        QByteArray messageKey = crypto::DmRatchet::nextSendingKey(viaAlternate ? session.alternate : session.ratchet, header);
        const auto wipeMessageKey = qScopeGuard([&messageKey] { wipeKey(messageKey); });

        // Written back before the message goes out. A chain step taken in memory and
        // lost to a crash would be taken again, using one key for two messages.
        DmSessionStore::store(account, t.user, t.device, masterKey, session);

        crypto::DmAddress to = here(t.user);
        to.deviceId = t.device;
        const DmMessageCrypto::Encrypted key = DmMessageCrypto::sealKey(messageKey, bodyKey, from, to, out.timestampMs, header, body);
        keys.append(dmwire::keyEntry(t.device, t.own, header, key));
    }

    // To a linked server's person (17g-2): each send has its id, which the statuses name; a new one every time.
    const bool remote = network::peer::isRemote(out.peer);
    out.sendId = remote ? dmwire::newSendId() : QString();
    const QString carries = out.editOf.isEmpty() ? out.messageId : out.editOf;

    // Their first message rides in the requests, as a whole send: their devices' keys and one's own (the home
    // server makes the copies for one's other devices once per send id). Someone on this server only for a friend
    // request (17h): their server hands each device its key, and no status follows.
    if (out.editOf.isEmpty() && awaitingFirst_ && awaitingFirst_(out.peer)) {
        const QString firstId = remote ? out.sendId : dmwire::newSendId();
        const QJsonObject first = dmwire::firstMessage(firstId, out.timestampMs, body, keys, peerList->version, ownList->version);

        // Never one their side could not keep with the request (FirstContactStore's cap): sendDmMessage() says so first.
        if (QJsonDocument(first).toJson(QJsonDocument::Compact).size() > network::FirstContactStore::kMaxFirstBytes)
            throw std::runtime_error("the first message is too large to ride in a request");
        if (!sendFirst_ || !sendFirst_(out.peer, first))
            throw std::runtime_error("the request with a first message could not go");
        emptyControlWanted_.remove(out.peer);
        if (!remote) return;
        sendStates_.sent(out.sendId, out.peer, carries, !out.editOf.isEmpty());
        sendStates_.markFirst(out.sendId);
        noteSendState(out.sendId, dmwire::SendState::Queued);
        if (firstSendIds_.size() >= 256) firstSendIds_.clear();
        firstSendIds_.insert(out.peer, out.sendId);
        emptyControlWanted_.remove(out.peer);
        return;
    }

    // Numbered, so the server's answer to it can be told from the answers to the others.
    out.seq = ++nextSeq_;
    if (socketManager_->sendDmEnvelope(dmwire::envelope(out.peer, out.timestampMs, body, keys, peerList->version,
                                                        ownList->version, out.editOf, out.sendId,
                                                        out.editOf.isEmpty() ? out.files : QStringList()),
                                       !out.editOf.isEmpty())) {
        answers_.sent(out.seq, out.peer);
        if (remote) sendStates_.sent(out.sendId, out.peer, carries, !out.editOf.isEmpty());
    }

    // A message through new sessions gives the other side its chains: no empty control needed for them.
    emptyControlWanted_.remove(out.peer);
    if (targets.size() > theirs) emptyControlWanted_.remove(own);
}

void DmMessageController::noteDecryptFailure(const QString& userId, const QString& deviceId) {
    const QString key = userId + QLatin1Char('/') + deviceId;
    if (++decryptFailures_[key] < kFailuresBeforeReset) return;

    // Once per kResetQuietMs per device: a backlog of what can never be read asks for one new session.
    QElapsedTimer& last = sessionResets_[key];
    if (last.isValid() && last.elapsed() < kResetQuietMs) return;
    last.start();
    decryptFailures_.remove(key);

    // The session no longer matches the device's: dropped, and set up again from its bundle
    // (device:true, saying it replaces one).
    qWarning() << "DM: messages from a device of" << userId << "keep failing to decrypt; setting the session up again";
    if (resetSession_) resetSession_(userId, deviceId);
}

void DmMessageController::flushWaiting() {
    const QString own = ownUserId();
    QList<Outgoing> keep;
    QList<Outgoing> failed;
    QSet<QString> held;

    for (Outgoing& out : waiting_) {
        // One behind another that still waits keeps waiting, so the order holds.
        if (held.contains(out.peer) || !ready(own) || (out.peer != own && !ready(out.peer)) || !canSend(out.peer)) {
            held.insert(out.peer);
            keep.append(out);
            continue;
        }
        try {
            transmit(out);
            out.sinceMs = QDateTime::currentMSecsSinceEpoch();
            recent_.append(out);
        } catch (const std::exception& e) {
            qWarning() << "DM: could not seal a waiting message to" << out.peer << "-" << e.what();
            failed.append(out);
        }
    }
    waiting_ = keep;
    if (!waiting_.isEmpty() || !recent_.isEmpty()) waitTimer_->start();
    for (Outgoing& out : failed) fail(out);
}

void DmMessageController::onSessionsReady(const QString& userId) {
    flushWaiting();

    // Sessions just set up that nothing went through: an empty control starts their chains, so the
    // other side can send at once rather than wait for this side's next message.
    if (!emptyControlWanted_.remove(userId)) return;
    if (userId == ownUserId()) sendOwnControl(DmControl::encodeEmpty());
    else sealAndSend(userId, DmControl::encodeEmpty(), QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Empty);
}

void DmMessageController::onOutgoingRequestAccepted(const QString& userId) {
    if (userId.isEmpty() || userId == ownUserId()) return;

    // Sealed for every device of theirs, as any message is; what waits for sessions goes once they are there.
    emptyControlWanted_.remove(userId);
    sealAndSend(userId, DmControl::encodeEmpty(), QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Empty);
}

void DmMessageController::onSessionsStarted(const QString& userId) {
    if (!userId.isEmpty()) emptyControlWanted_.insert(userId);
}

void DmMessageController::onDeviceLinked() {
    // What was written while this device was not linked asks for its sessions now.
    const QString own = ownUserId();
    QSet<QString> asked;
    for (const Outgoing& out : std::as_const(waiting_)) {
        if (out.peer == own || asked.contains(out.peer) || ready(out.peer)) continue;
        asked.insert(out.peer);
        if (prepareSessions_) prepareSessions_(out.peer);
    }
    if (!waiting_.isEmpty() && !ready(own) && prepareSessions_) prepareSessions_(own);
    flushWaiting();
}

void DmMessageController::onSessionsFailed(const QString& userId, const QString& error) {
    // One's own devices could not be had: nothing waits for anyone then. Someone else's: what is theirs.
    const bool own = userId == ownUserId();
    qWarning() << "DM: sessions with the devices of" << userId << "could not be set up:" << error;
    QList<Outgoing> failed;
    for (auto it = waiting_.begin(); it != waiting_.end();) {
        // A control for one's own devices waits on (see kOwnWaitMs), and asks again.
        if ((own || it->peer == userId) && it->kind != OutgoingKind::Own) {
            failed.append(*it);
            it = waiting_.erase(it);
        } else {
            ++it;
        }
    }
    for (Outgoing& out : failed) fail(out);
}

bool DmMessageController::retryable(const QString& reason) {
    // Refused for who the two are, not for now: sending it again changes nothing.
    return reason != QLatin1String("BLOCKED") && reason != QLatin1String("BLOCKED_BY_YOU")
        && reason != QLatin1String("NO_DM_SESSION");
}

QString DmMessageController::notSentText(const QString& reason, bool full, const QString& peerName) const {
    const auto tr = [](const char* key) { return QCoreApplication::translate("DmMessageController", key); };

    // Waited out, or some device could not be reached.
    if (reason.isEmpty() || reason == QLatin1String("DEVICES_CHANGED") || reason == QLatin1String("NO_DEVICES"))
        return (full ? tr("messageBox.dmDevicesUnreachable.body") : tr("messageBox.dmDevicesUnreachable.short")).arg(peerName);

    if (reason == QLatin1String("RATE_LIMITED")) return tr("messageBox.dmSendRateLimited.body").arg(peerName);
    if (reason == QLatin1String("DEVICE_NOT_LINKED") || reason == QLatin1String("DEVICE_REQUIRED"))
        return tr("messageBox.dmSendNotLinked.body").arg(peerName);
    if (reason == QLatin1String("BLOCKED") || reason == QLatin1String("BLOCKED_BY_YOU"))
        return tr("messageBox.dmSendBlocked.body").arg(peerName);
    if (reason == QLatin1String("NO_DM_SESSION")) return tr("messageBox.dmMessageNotSent.body");

    // The server's own trouble, or a refusal this client does not expect.
    return tr("messageBox.dmSendServerError.body").arg(peerName);
}

void DmMessageController::fail(Outgoing out, const QString& reason) {
    const QString peer = out.peer;
    switch (out.kind) {
        case OutgoingKind::Message: {
            // Shown already: tried again, or taken back, as the user says. Asked from the event loop.
            QPointer<DmMessageController> self(this);
            const QString account = session_->dmAccountId();
            QTimer::singleShot(0, this, [self, out, account, reason]() mutable {
                if (!self || self->session_->dmAccountId() != account) {
                    wipe(out);
                    return;
                }
                const QString title = QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title");
                const QString text = self->notSentText(reason, true, self->shownNameForUserId(out.peer));

                // Nothing to try again: said, and taken back.
                if (!retryable(reason)) {
                    self->prompts_->warn(title, text);
                    if (!self || self->session_->dmAccountId() != account) {
                        wipe(out);
                        return;
                    }
                    self->discardSent(out.peer, out.messageId);
                    wipe(out);
                    return;
                }

                const bool retry = self->prompts_->confirmChoice(
                    title, text,
                    QCoreApplication::translate("DmMessageController", "button.retry"),
                    QCoreApplication::translate("DmMessageController", "button.discard"));
                if (!self || self->session_->dmAccountId() != account) {
                    wipe(out);
                    return;
                }
                if (retry) {
                    out.resent = false;
                    if (self->invalidateSessions_) {
                        self->invalidateSessions_(out.peer);
                        self->invalidateSessions_(self->ownUserId());
                    }
                    self->deliver(out);
                    return;
                }
                self->discardSent(out.peer, out.messageId);
                wipe(out);
            });
            return;
        }
        case OutgoingKind::Control:
            prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
                           notSentText(reason, false, shownNameForUserId(peer)));
            break;
        case OutgoingKind::Call:
        case OutgoingKind::Own:
        case OutgoingKind::Empty:
            qWarning() << "DM: a" << (out.kind == OutgoingKind::Call ? "call signal"
                                      : out.kind == OutgoingKind::Own ? "control for own devices" : "empty control")
                       << "to" << peer << "was not sent:" << (reason.isEmpty() ? QStringLiteral("not ready") : reason);
            break;
    }
    wipe(out);
}

void DmMessageController::discardSent(const QString& peerUserId, const QString& messageId) {
    if (messageId.isEmpty()) return;
    const QString own = ownUserId();

    session_->updateEphemeralMessage(peerUserId, messageId, [&own](Message& m) {
        if (QString::number(m.userId()) != own) return;
        m.setDeleted(true);
        m.setContent(QString());
    });
    forgetImagesOf(peerUserId, own, messageId, true);
    if (DmHistoryStore::deleteMessageRecord(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), own, messageId))
        emit messageRemovalKept(peerUserId, messageId);
    if (peerUserId == session_->currentDmPeerId()) uiController_->getMessageModel()->deleteMessage(messageId);
}

bool DmMessageController::sealAndSend(const QString& toUserId, const QString& body, qint64 timestampMs,
                                      OutgoingKind kind, const QString& messageId) {
    if (toUserId.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    // Closed by the home server (17g-3): refused here, and no session is ever set up again for it.
    if (isClosed(toUserId)) return false;

    // Whether this side keeps it, and which message it is, sealed with it.
    const bool keep = toUserId == ownUserId()
        || dmconv::state(session_->dmAccountId(), toUserId, session_->dmMasterKey()).keepOutgoing;

    Outgoing out;
    out.peer = toUserId;
    out.timestampMs = timestampMs;
    out.kind = kind;
    out.messageId = messageId;
    // An address nobody was found at: applied here by the caller, kept here, never delivered (17g-2b).
    if (network::peer::isUnanswered(toUserId)) {
        keepUnansweredHere(out);
        return true;
    }

    // A request to a linked server's person still waiting for its first message (17g-3b): only what the user wrote
    // rides in it. A marker sent before it (the key log's heads, once a contact link verified the person) would take
    // the request's place and leave the user's first message nowhere to go: it is not sent.
    // A friend request (17h) is the one marker that may be a request's first message.
    if (kind != OutgoingKind::Message && !DmControl::isFriendMarker(body) && awaitingFirst_ && awaitingFirst_(toUserId)) {
        qInfo() << "DM: only the first message goes to" << toUserId << "before the request; a marker was not sent";
        return false;
    }
    out.sealedText = DmEnvelope::seal(keep, messageId.isEmpty() ? DmEnvelope::newId() : messageId, body);

    // Counted for presence, which waits behind everything else this device sends (17h); a few seconds' worth.
    if (!body.startsWith(DmControl::presencePrefix())) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        recentSends_.append(now);
        while (!recentSends_.isEmpty() && (recentSends_.size() > 256 || now - recentSends_.first() > 60 * 1000)) recentSends_.removeFirst();
    }

    // To a linked server's person, what they wrote names its files for the home server to push first (17g-3); a
    // Retry names them again, so they are pushed again.
    if (kind == OutgoingKind::Message && network::peer::isRemote(toUserId)) {
        out.files = plexuspeople::filesOf(body);

        // Its words, for a resend while the conversation is not open (DEVICES_CHANGED); a few, in memory only.
        if (!messageId.isEmpty()) {
            if (remoteTexts_.size() >= 64) remoteTexts_.clear();
            remoteTexts_.insert(messageId, body);
        }
    }
    return deliver(out);
}

bool DmMessageController::sendOwnControl(const QString& marker) {
    if (marker.isEmpty() || session_->dmAccountId().isEmpty()) return false;
    return sealAndSend(ownUserId(), marker, QDateTime::currentMSecsSinceEpoch(), OutgoingKind::Own);
}

bool DmMessageController::sendControl(const QString& toUserId, DmControl::Kind kind,
                                      const std::function<void(DmConversationState::State&)>& change) {
    if (toUserId.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    if (!sealAndSend(toUserId, DmControl::encode(kind), QDateTime::currentMSecsSinceEpoch())) return false;

    // After the marker: everything this side sends from now on follows it.
    if (change) {
        try {
            DmConversationState::State state = DmConversationState::load(session_->dmAccountId(), toUserId, session_->dmMasterKey());
            change(state);
            DmConversationState::store(session_->dmAccountId(), toUserId, session_->dmMasterKey(), state);
        } catch (const std::exception& e) {
            qWarning() << "DM: could not record the agreement with" << toUserId << "-" << e.what();
        }
    }
    return true;
}

bool DmMessageController::sendEndMarker(const QString& peerUserId) {
    // Now or not at all: the sessions go right after it.
    if (!ready(ownUserId()) || !ready(peerUserId)) return false;
    return sendControl(peerUserId, DmControl::Kind::End);
}

bool DmMessageController::sendDmMessage(const QString& toUserId, const QString& typed) {
    // What is typed can never pass for a marker.
    const QString plaintext = DmControl::stripTyped(typed);
    if (toUserId.isEmpty() || plaintext.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    // A first message to someone on a linked server rides in the request, which their side keeps whole until it
    // is accepted: never larger than that can be (17g-2).
    if (network::peer::isRemote(toUserId) && awaitingFirst_ && awaitingFirst_(toUserId) && plaintext.toUtf8().size() > kMaxFirstPlainBytes) {
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
                       QCoreApplication::translate("DmMessageController", "messageBox.dmFirstTooLong.body").arg(kMaxFirstPlainBytes / 1024));
        return false;
    }

    utils::AttachmentImages::instance().setDmAccount(session_->dmAccountId());
    utils::AttachmentFiles::instance().setDmAccount(session_->dmAccountId());

    const QString ownUserIdText = ownUserId();
    const qint64 timestampMs = QDateTime::currentMSecsSinceEpoch();
    const QString messageId = DmEnvelope::newId();
    const bool keepOutgoing = dmconv::state(session_->dmAccountId(), toUserId, session_->dmMasterKey()).keepOutgoing;

    // Shown and kept at once; on its way when the sessions with every device are known. To an address nobody was
    // found at (17g-2b): kept here as a found one's first message is shown, and never sent.
    // A later message (another device of one's own, which holds no waiting request) is answered here as a found
    // pending conversation's server answers it.
    const bool unanswered = network::peer::isUnanswered(toUserId);
    const bool firstKept = unanswered && awaitingFirst_ && awaitingFirst_(toUserId) && keepFirstHere_ && keepFirstHere_(toUserId);
    if (!unanswered && !sealAndSend(toUserId, plaintext, timestampMs, OutgoingKind::Message, messageId)) {
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
        return false;
    }

    Message msg(session_->user().username(), plaintext, QDateTime::fromMSecsSinceEpoch(timestampMs));
    msg.setId(messageId);
    msg.setUserId(session_->user().userId());

    if (!keepOutgoing) {
        session_->appendEphemeralMessage(toUserId, msg);
    } else {
        DmHistoryStore::MessageRecord record{ ownUserIdText, toUserId, plaintext, timestampMs };
        record.id = messageId;
        DmHistoryStore::appendMessage(session_->dmAccountId(), toUserId, session_->dmMasterKey(), record);
        emit messageKept(toUserId, messageId, true, plaintext, timestampMs);
    }

    emit lastMessagePreviewChanged(toUserId, previewOf(plaintext), false);

    if (toUserId == session_->currentDmPeerId()) {
        uiController_->getMessageModel()->addMessage(msg);
    }

    // Queued, as a found one's first message is while its requests travel; it stays so.
    if (unanswered && firstKept) {
        const QString sendId = dmwire::newSendId();
        sendStates_.sent(sendId, toUserId, messageId);
        sendStates_.markFirst(sendId);
        noteSendState(sendId, dmwire::SendState::Queued);
        if (firstSendIds_.size() >= 256) firstSendIds_.clear();
        firstSendIds_.insert(toUserId, sendId);
        tickUnanswered();
    } else if (unanswered) {
        Outgoing later;
        later.peer = toUserId;
        later.kind = OutgoingKind::Message;
        later.messageId = messageId;
        keepUnansweredHere(later);
    }
    return true;
}

// --- History mode ---

namespace {
    namespace Mode = synapsys::utils::DmHistoryMode;

    Mode::State stateOf(const DmConversationState::State& s) { return { s.keepOutgoing, s.keepIncoming, s.agreedMode }; }

    void assign(DmConversationState::State& s, const Mode::State& m) {
        s.keepOutgoing = m.keepOutgoing;
        s.keepIncoming = m.keepIncoming;
        s.agreedMode   = m.agreed;
    }
}

bool DmMessageController::applyStep(const QString& peerUserId, const Mode::Step& step) {
    if (step.send != DmControl::Kind::None) {
        const bool sent = sendControl(peerUserId, step.send, [&step](DmConversationState::State& s) {
            Mode::State m = stateOf(s);
            Mode::afterSend(m, step);
            assign(s, m);
        });
        if (!sent) return false;
    }

    if (step.event != Event::None) recordEvent(peerUserId, step.event, step.byMe, step.toDisk);

    if (step.outgoingAfter)
        emit historyModeChanged(peerUserId, dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).ephemeral());
    return true;
}

void DmMessageController::requestHistoryMode(const QString& peerUserId, bool keep) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    bool readable = true;
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), &readable);
    if (!readable) return;

    const Mode::Step step = Mode::request(stateOf(state), keep);
    if (step.pending) {
        prompts_->info(QCoreApplication::translate("DmMessageController", "messageBox.historyRequestPending.title"),
                       QCoreApplication::translate("DmMessageController", "messageBox.historyRequestPending.body")
                           .arg(usernameForUserId(peerUserId)));
        return;
    }

    if (step.send == DmControl::Kind::None) return;
    if (!applyStep(peerUserId, step))
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
                       QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
}

bool DmMessageController::sendExportNotice(const QString& peerUserId) {
    bool readable = true;
    const DmConversationState::State s = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), &readable);
    if (!readable) return false;
    const bool keptOnDisk = s.keepOutgoing && s.keepIncoming;

    if (!sendControl(peerUserId, DmControl::Kind::Exported)) return false;
    recordEvent(peerUserId, Event::Exported, true, keptOnDisk);
    return true;
}

void DmMessageController::onControl(const QString& fromUserId, DmControl::Kind kind) {
    // What the marker itself changes, written down at once.
    bool readable = true;
    DmConversationState::State s = dmconv::state(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), &readable);
    if (!readable) return;

    Mode::State state = stateOf(s);
    const bool wasEphemeral = s.ephemeral();
    const Mode::Step step = Mode::received(state, kind);
    assign(s, state);
    try {
        DmConversationState::store(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), s);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the agreement with" << fromUserId << "-" << e.what();
    }

    const QString peerName = shownNameForUserId(fromUserId);
    if (step.event == Event::RequestedOn || step.event == Event::RequestedOff || step.event == Event::Exported)
        emit lastMessagePreviewChanged(fromUserId, eventText(step.event, false, peerName),
                                       fromUserId != session_->currentDmPeerId());

    if (!step.ask) {
        applyStep(fromUserId, step);
        if (s.ephemeral() != wasEphemeral && !step.outgoingAfter) emit historyModeChanged(fromUserId, s.ephemeral());
        return;
    }

    const bool keep = step.askKeep;
    const QString accountId = session_->dmAccountId();

    // One question at a time per person: a request that comes while one is
    // queued, open or held is not recorded or asked again.
    if (historyAsked_.contains(historyKey(accountId, fromUserId))) {
        qInfo() << "DM history request from" << fromUserId << "while one is still being asked; dropped";
        return;
    }

    // Turned down a moment ago: answered the same way, without a question
    // and without another line in the conversation.
    const auto declined = historyDeclined_.constFind(historyKey(accountId, fromUserId, Mode::modeName(keep)));
    if (declined != historyDeclined_.constEnd() && !declined->hasExpired(kDeclinedAskedAgainMs)) {
        Mode::Step quiet;
        quiet.send = keep ? DmControl::Kind::DeclinedOn : DmControl::Kind::DeclinedOff;
        applyStep(fromUserId, quiet);
        return;
    }

    recordEvent(fromUserId, step.event, false, false);
    historyAsked_.insert(historyKey(accountId, fromUserId));

    // Asked after this returns: the prompt runs its own event loop, and more
    // of this conversation may arrive while it is open.
    QPointer<DmMessageController> self(this);
    QTimer::singleShot(0, this, [self, fromUserId, keep] {
        if (self) self->askHistoryQuestion(fromUserId, keep);
    });
}

QString DmMessageController::historyKey(const QString& accountId, const QString& peerUserId, const QString& mode) {
    return accountId + QLatin1Char('|') + peerUserId + QLatin1Char('|') + mode;
}

void DmMessageController::askHistoryQuestion(const QString& peerUserId, bool keep) {
    const QString accountId = session_->dmAccountId();
    if (accountId.isEmpty()) return;

    // Held while the lock is up, once per person: a second marker from the
    // same peer meanwhile only changes what is asked.
    auto hold = [&] {
        const bool queued = heldQuestions_.contains(peerUserId);
        heldQuestions_[peerUserId] = { accountId, keep };
        if (queued) return;

        qInfo() << "DM history question from" << peerUserId << "held until the app lock is closed";
        QPointer<DmMessageController> self(this);
        AppLockController::whenUnlocked(this, [self, peerUserId] {
            if (!self) return;
            const auto held = self->heldQuestions_.take(peerUserId);
            if (held.accountId.isEmpty() || held.accountId != self->session_->dmAccountId()) {
                self->historyAsked_.remove(historyKey(held.accountId, peerUserId));
                return;
            }
            self->askHistoryQuestion(peerUserId, held.keep);
        });
    };

    if (AppLockController::isLocked()) {
        hold();
        return;
    }

    // A question names the person by username, which nobody else can wear.
    const QString askedBy = usernameForUserId(peerUserId);
    const bool yes = prompts_->confirm(
        QCoreApplication::translate("DmMessageController", keep ? "messageBox.historyOnRequest.title"
                                                                 : "messageBox.historyOffRequest.title"),
        QCoreApplication::translate("DmMessageController", keep ? "messageBox.historyOnRequest.body"
                                                                 : "messageBox.historyOffRequest.body").arg(askedBy));

    // Closed by the lock coming up: not a "no", and not sent as one.
    if (AppLockController::isLocked()) {
        hold();
        return;
    }

    // Answered: the next request from this person is a new question, unless this was a no.
    historyAsked_.remove(historyKey(accountId, peerUserId));
    if (!yes) historyDeclined_[historyKey(accountId, peerUserId, Mode::modeName(keep))].start();

    bool readable = true;
    const DmConversationState::State now = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), &readable);
    if (!readable) return;
    applyStep(peerUserId, yes ? Mode::agree(stateOf(now), keep) : Mode::decline(keep));
}

// --- Receiving ---

void DmMessageController::onDmMessageReceived(const dmwire::Incoming& in) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || session_->dmDeviceId().isEmpty()) return;

    const QString own = ownUserId();
    const QString sender = in.sentCopy ? own : in.fromUserId;
    const QString peer = in.sentCopy ? in.toUserId : in.fromUserId;

    // Never from this device itself, and a person's message never claims to be one's own.
    if (in.fromDeviceId == session_->dmDeviceId() || (!in.sentCopy && in.fromUserId == own)) return;

    QString plaintext;
    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(account, sender, in.fromDeviceId, session_->dmMasterKey());

        crypto::DmAddress from = here(sender);
        from.deviceId = in.fromDeviceId;
        crypto::DmAddress to = self();
        to.deviceId = session_->dmDeviceId();

        // The active ratchet, then the receive-only alternate of a collision. Each keeps the step
        // it took only if the message opened: none of a forged one survives.
        const auto open = [&](const QByteArray& messageKey) {
            try {
                QByteArray bodyKey = DmMessageCrypto::openKey(messageKey, in.key, from, to, in.timestampMs, in.header, in.body);
                const auto wipeBodyKey = qScopeGuard([&bodyKey] { wipeKey(bodyKey); });

                // The body names the conversation's two people: the sender's peer is
                // this account, or, on a copy of one's own, whom it was sent to.
                plaintext = DmMessageCrypto::openBody(bodyKey, in.body, here(sender), here(in.sentCopy ? in.toUserId : own),
                                                      in.timestampMs);
                return true;
            } catch (const std::exception&) {
                return false;
            }
        };
        if (DmSessionStore::receive(dmSession, in.header, open, QDateTime::currentMSecsSinceEpoch())
            == DmSessionStore::Opened::None)
            throw std::runtime_error("no session with the device opens it");

        DmSessionStore::storeLater(account, sender, in.fromDeviceId, session_->dmMasterKey(), dmSession);
        decryptFailures_.remove(sender + QLatin1Char('/') + in.fromDeviceId);

        // A session that could not send yet may have its chains now: what waited for it goes.
        if (!waiting_.isEmpty()) QTimer::singleShot(0, this, &DmMessageController::flushWaiting);
    } catch (const std::exception& e) {
        qWarning() << "Failed to decrypt DM from" << sender << ":" << e.what();
        noteDecryptFailure(sender, in.fromDeviceId);
        return;
    }

    std::optional<DmEnvelope::Opened> opened = DmEnvelope::open(plaintext);
    wipeText(plaintext);
    if (!opened) {
        // The ratchet step was real and is kept; the message, which says
        // neither whether its sender keeps it nor which it is, is not.
        qWarning() << "Dropping a DM from" << sender << "that has no envelope";
        return;
    }
    const auto wipeOpened = qScopeGuard([&opened] { wipeText(opened->body); });

    // To oneself: a control between one's own devices.
    if (in.sentCopy && in.toUserId == own) {
        onOwnControl(opened->body, in.fromDeviceId);
        return;
    }

    // From a linked server's person (17g-3): every file id it names becomes the one this server parked that file
    // under, and every sticker, emoji, mention, channel or forward source of theirs neutral words, before anything
    // keeps or shows it (an edit's new text too); their ids name nothing here. One's own copy keeps its ids: those
    // files are this server's.
    if (!in.sentCopy && network::peer::isRemote(peer)) {
        const QString taken = plexuspeople::takeIncoming(opened->body, socketManager_->fingerprintOfPeer(peer), neutralWords());
        wipeText(opened->body);
        opened->body = taken;
    }

    if (!in.editOf.isEmpty()) {
        applyEdit(peer, sender, in.editOf, opened->keep, opened->body);
        return;
    }

    if (in.sentCopy) {
        // Another own device's presence to a friend (17h): only who sends refreshes learns from it.
        QString state;
        qint64 untilMs = 0;
        if (opened->body.startsWith(DmControl::presencePrefix()) && DmControl::parsePresence(opened->body, state, untilMs))
            emit ownPresenceSeen(in.fromDeviceId, state, untilMs);
        onOwnCopy(peer, opened->keep, opened->id, opened->body, in.timestampMs);
        return;
    }

    const QString body = opened->body;
    if (DmControl::isMarker(body)) {
        const DmControl::Kind kind = DmControl::parse(body);
        switch (kind) {
            case DmControl::Kind::Delete:
                applyPeerDelete(peer, DmControl::deleteTarget(body));
                return;

            // Either side may pin either side's message; the one named has to be in the conversation.
            case DmControl::Kind::Pin:
            case DmControl::Kind::Unpin:
                applyPin(peer, DmControl::pinTarget(body), kind == DmControl::Kind::Pin, peer);
                return;

            // Either side may react to either side's message, as the sender, never as anyone else.
            case DmControl::Kind::React:
            case DmControl::Kind::Unreact: {
                QString id, key;
                bool on = false;
                if (DmControl::parseReaction(body, id, key, on)) applyReaction(peer, id, key, on, network::peer::numericId(peer));
                return;
            }

            // A ring, an answer, a refusal or an end: DmCallController's. A ring carries the call's key.
            case DmControl::Kind::Call: {
                QJsonObject signal;
                if (DmControl::parseCall(body, signal)) emit callSignalReceived(peer, signal, in.timestampMs);
                return;
            }

            // "Compare safety words" opened on the other side of the conversation's call: DmCallController's.
            case DmControl::Kind::VerifyCall: {
                QString nonce;
                if (DmControl::parseVerifyCall(body, nonce)) emit verifyCallReceived(peer, nonce);
                return;
            }

            // The other side's key log head: KeyLogController's, which checks it against this device's (17b-2).
            case DmControl::Kind::LogHead: {
                QString payload;
                if (DmControl::parseLogHead(body, payload)) emit logHeadReceived(peer, payload);
                return;
            }

            // A server's head as a linked server's person holds it: KeyLogController's too (17g-2b).
            case DmControl::Kind::PeerHead: {
                QString payload;
                if (DmControl::parsePeerHead(body, payload)) emit peerHeadReceived(peer, payload);
                return;
            }

            case DmControl::Kind::End:
                emit sessionEndedByPeer(peer);
                return;

            // Friends (17h): a request or its answer, and a friend's presence. FriendsController's; never shown,
            // never unread, never a notification.
            case DmControl::Kind::Friend: {
                bool accept = false;
                if (DmControl::parseFriend(body, accept)) emit friendMarkerReceived(peer, accept, in.timestampMs);
                return;
            }
            case DmControl::Kind::Presence: {
                QString state;
                qint64 untilMs = 0;
                if (DmControl::parsePresence(body, state, untilMs))
                    emit presenceReceived(peer, in.fromDeviceId, state, untilMs, in.timestampMs);
                return;
            }

            // Between one's own devices only: from someone else, nothing.
            case DmControl::Kind::RequestAnswered:
            case DmControl::Kind::PeerName:
            case DmControl::Kind::PeerPending:
            case DmControl::Kind::RequestCanceled:
            case DmControl::Kind::DeviceName:
            case DmControl::Kind::AccountKeys:
            case DmControl::Kind::AccountKeysAck:
            case DmControl::Kind::SyncHead:
            case DmControl::Kind::KeysNeed:
            case DmControl::Kind::KeysNone:
            case DmControl::Kind::Edit:
            case DmControl::Kind::None:
                return;

            default:
                onControl(peer, kind);
                return;
        }
    }

    onPeerMessage(peer, opened->keep, opened->id, body, in.timestampMs);
}

void DmMessageController::onOwnControl(const QString& body, const QString& fromDeviceId) {
    switch (DmControl::parse(body)) {
        case DmControl::Kind::RequestAnswered: {
            QString peer;
            bool accepted = false;
            if (DmControl::parseRequestAnswered(body, peer, accepted)) emit requestAnsweredElsewhere(peer, accepted);
            return;
        }
        case DmControl::Kind::PeerPending: {
            // Another device of one's own sent a request to a linked server's person, or it ended there (17g-2b).
            QString peer;
            bool pending = false;
            if (DmControl::parsePeerPending(body, peer, pending)) emit remotePendingElsewhere(peer, pending);
            return;
        }
        case DmControl::Kind::RequestCanceled: {
            // Another device of one's own canceled a request it sent (17g-3b): gone here too, nothing sent from here.
            QString peer;
            if (DmControl::parseRequestCanceled(body, peer)) emit requestCanceledElsewhere(peer);
            return;
        }
        case DmControl::Kind::PeerName: {
            // A linked server's person's username, as a lookup on another device of one's own gave it (17g-2b).
            QString peer, name;
            if (DmControl::parsePeerName(body, peer, name)) network::PlexusPeersStore::instance().noteName(peer, name);
            return;
        }
        case DmControl::Kind::DeviceName: {
            QString device, name;
            if (DmControl::parseDeviceName(body, device, name))
                emit ownDeviceNamed(device, network::DeviceIdentity::cleanName(name));
            return;
        }
        case DmControl::Kind::AccountKeys: {
            QJsonObject json;
            std::optional<network::AccountKeys::Keys> keys;
            if (DmControl::parseAccountKeys(body, json)) keys = network::AccountKeys::fromJson(json);
            bool grew = false;
            const bool stored = keys && network::AccountKeys::import(session_->dmAccountId(), session_->dmMasterKey(), *keys, &grew);
            const quint32 version = keys ? keys->version : 0;
            if (keys) keys->wipe();
            if (!stored) qWarning() << "DM: account keys from another device were not taken";

            // Held now (taken, or the preferred pair of that version kept): the sender stops sending them.
            if (stored) sendOwnControl(DmControl::encodeAccountKeysAck(version));
            emit accountKeysReceived(stored, grew);
            return;
        }
        case DmControl::Kind::AccountKeysAck: {
            quint32 version = 0;
            if (DmControl::parseAccountKeysAck(body, version))
                network::AccountKeys::acknowledge(session_->dmAccountId(), session_->dmMasterKey(), fromDeviceId, version);
            return;
        }
        case DmControl::Kind::SyncHead: {
            quint64 counter = 0;
            QByteArray hash;
            if (DmControl::parseSyncHead(body, counter, hash) && model::ids::isDeviceId(fromDeviceId))
                emit syncHeadReceived(fromDeviceId, counter, hash);
            return;
        }
        case DmControl::Kind::KeysNeed: {
            quint32 version = 0;
            if (DmControl::parseKeysNeed(body, version) && model::ids::isDeviceId(fromDeviceId))
                emit keysNeeded(fromDeviceId, version);
            return;
        }
        case DmControl::Kind::KeysNone: {
            quint32 version = 0;
            if (DmControl::parseKeysNone(body, version) && model::ids::isDeviceId(fromDeviceId))
                emit keysAbsent(fromDeviceId, version);
            return;
        }
        default:
            // The empty control only starts a session's chains; anything else is not known here.
            if (!DmControl::isEmptyControl(body))
                qWarning() << "DM: dropping an unknown control from another device of this account";
            return;
    }
}

void DmMessageController::onOwnCopy(const QString& peerUserId, bool keep, const QString& id, QString body, qint64 timestampMs) {
    const QString account = session_->dmAccountId();
    const QString own = ownUserId();

    // A friend marker or a presence another own device sent (17h): the friends record carries what they changed.
    // Never a conversation made from one.
    if (DmControl::isFriendMarker(body) || body.startsWith(DmControl::presencePrefix())) return;

    // A conversation another device started, or one this device has not heard of: it has it now.
    if (!dmconv::exists(account, peerUserId, own)) {
        try {
            DmConversationState::store(account, peerUserId, session_->dmMasterKey(), {});
        } catch (const std::exception& e) {
            qWarning() << "DM: could not record the conversation with" << peerUserId << "-" << e.what();
            return;
        }
    }

    if (DmControl::isMarker(body)) {
        const DmControl::Kind kind = DmControl::parse(body);
        switch (kind) {
            case DmControl::Kind::Delete:
                applyOwnDelete(peerUserId, DmControl::deleteTarget(body), false);
                return;
            case DmControl::Kind::Pin:
            case DmControl::Kind::Unpin:
                applyPin(peerUserId, DmControl::pinTarget(body), kind == DmControl::Kind::Pin, own);
                return;
            case DmControl::Kind::React:
            case DmControl::Kind::Unreact: {
                QString target, key;
                bool on = false;
                if (DmControl::parseReaction(body, target, key, on)) applyReaction(peerUserId, target, key, on, network::peer::numericId(own));
                return;
            }
            case DmControl::Kind::Call: {
                QJsonObject signal;
                if (DmControl::parseCall(body, signal)) emit ownCallSignalReceived(peerUserId, signal);
                return;
            }
            case DmControl::Kind::End:
                emit sessionEndedByOwnDevice(peerUserId);
                return;

            // The history switch is the person's: what another own device said, this one now says too.
            case DmControl::Kind::SetOn:
            case DmControl::Kind::SetOff:
            case DmControl::Kind::RequestOn:
            case DmControl::Kind::RequestOff:
            case DmControl::Kind::DeclinedOn:
            case DmControl::Kind::DeclinedOff: {
                bool readable = true;
                DmConversationState::State s = dmconv::state(account, peerUserId, session_->dmMasterKey(), &readable);
                if (!readable) return;
                const bool wasEphemeral = s.ephemeral();
                if (kind == DmControl::Kind::SetOn || kind == DmControl::Kind::SetOff) {
                    // As Mode::agree on the device that sent it: a switch already agreed to is
                    // complete now; otherwise the marker is this side agreeing, and says so.
                    const QString mode = kind == DmControl::Kind::SetOn ? QStringLiteral("on") : QStringLiteral("off");
                    s.keepOutgoing = kind == DmControl::Kind::SetOn;
                    if (s.agreedMode == mode) s.agreedMode.clear();
                    else s.agreedMode = mode;
                } else if (kind == DmControl::Kind::RequestOn || kind == DmControl::Kind::RequestOff) {
                    s.agreedMode = kind == DmControl::Kind::RequestOn ? QStringLiteral("on") : QStringLiteral("off");
                } else {
                    s.agreedMode.clear();
                }
                try {
                    DmConversationState::store(account, peerUserId, session_->dmMasterKey(), s);
                } catch (const std::exception& e) {
                    qWarning() << "DM: could not record the agreement with" << peerUserId << "-" << e.what();
                }
                if (s.ephemeral() != wasEphemeral) emit historyModeChanged(peerUserId, s.ephemeral());
                return;
            }
            case DmControl::Kind::Exported: {
                const DmConversationState::State s = dmconv::state(account, peerUserId, session_->dmMasterKey());
                recordEvent(peerUserId, Event::Exported, true, s.keepOutgoing && s.keepIncoming);
                return;
            }
            default:
                return;
        }
    }

    // Already here (sent from this device before a resend): once is enough.
    bool historyUnreadable = false;
    if (idTaken(peerUserId, id, &historyUnreadable)) return;
    if (historyUnreadable) noteUnreadableHistory(peerUserId);

    const DmConversationState::State state = dmconv::state(account, peerUserId, session_->dmMasterKey());
    const bool kept = keep && state.keepOutgoing && !historyUnreadable;

    Message msg(session_->user().username(), body, QDateTime::fromMSecsSinceEpoch(timestampMs));
    msg.setId(id);
    msg.setUserId(session_->user().userId());

    if (!kept) {
        session_->appendEphemeralMessage(peerUserId, msg);
    } else {
        DmHistoryStore::MessageRecord record{ own, peerUserId, body, timestampMs };
        record.id = id;
        DmHistoryStore::appendMessage(account, peerUserId, session_->dmMasterKey(), record);
        emit messageKept(peerUserId, id, true, body, timestampMs);
    }

    // Its files are this device's to fetch too.
    utils::AttachmentImages::instance().setDmAccount(account);
    utils::AttachmentFiles::instance().setDmAccount(account);
    for (const auto& image : utils::MessageMarkup::attachments(body)) utils::AttachmentImages::instance().collect(image, kept);
    for (const auto& file : utils::MessageMarkup::files(body)) utils::AttachmentFiles::instance().collect(file, kept);

    // One's own: never unread.
    emit lastMessagePreviewChanged(peerUserId, previewOf(body), false);
    if (peerUserId == session_->currentDmPeerId()) uiController_->getMessageModel()->addMessage(msg);
}

void DmMessageController::onPeerMessage(const QString& fromUserId, bool keepBit, const QString& id, const QString& plaintext,
                                        qint64 timestampMs) {
    // An id already in the conversation, either side's, can only be
    // there to aim an edit or a deletion at the other message.
    bool historyUnreadable = false;
    if (idTaken(fromUserId, id, &historyUnreadable)) {
        qWarning() << "Dropping a DM from" << fromUserId << "under an id already used";
        return;
    }

    // The ratchet step is real and kept; the saved history it would be
    // added to cannot be read. Dropping the message would lose it for
    // good (its copy on the server goes once delivered), so it is shown
    // for this session, as one that is not kept, and the user is told.
    if (historyUnreadable) noteUnreadableHistory(fromUserId);

    // Kept only if the sender keeps it and this side agreed to keep
    // what it sends: neither the server nor the peer alone can make
    // this side keep what the other did not.
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), fromUserId, session_->dmMasterKey());
    const bool keep = keepBit && state.keepIncoming && !historyUnreadable;
    noteKeepBit(fromUserId, keepBit, state.keepIncoming);

    QString displayName = usernameForUserId(fromUserId);
    Message msg(displayName, plaintext, QDateTime::fromMSecsSinceEpoch(timestampMs));
    msg.setId(id);
    msg.setUserId(network::peer::numericId(fromUserId));

    if (!keep) {
        session_->appendEphemeralMessage(fromUserId, msg);
    } else {
        DmHistoryStore::MessageRecord record{ fromUserId, ownUserId(), plaintext, timestampMs };
        record.id = id;
        DmHistoryStore::appendMessage(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), record);
        emit messageKept(fromUserId, id, false, plaintext, timestampMs);
    }

    // Collected now, whether or not anyone is looking: the server keeps a
    // DM file only until every device it went to has it.
    utils::AttachmentImages::instance().setDmAccount(session_->dmAccountId());
    utils::AttachmentFiles::instance().setDmAccount(session_->dmAccountId());
    for (const auto& image : utils::MessageMarkup::attachments(plaintext))
        utils::AttachmentImages::instance().collect(image, keep);
    for (const auto& file : utils::MessageMarkup::files(plaintext))
        utils::AttachmentFiles::instance().collect(file, keep);

    // Open and in front: a conversation left open behind another window
    // is not being read.
    const bool isActive = (fromUserId == session_->currentDmPeerId());
    const bool seen = isActive && QGuiApplication::applicationState() == Qt::ApplicationActive;
    emit lastMessagePreviewChanged(fromUserId, previewOf(plaintext), !seen);
    emit messageArrived(fromUserId, id, timestampMs, seen);
    if (!seen) emit directMessageArrived(fromUserId, displayName);

    if (isActive) {
        UiMessageModel* model = uiController_->getMessageModel();
        model->addMessage(msg);
        // Open behind another window: the line goes above the first that came meanwhile.
        if (!seen && !model->hasNewMessages()) model->setNewMessagesLine(msg.id());
    }
}

void DmMessageController::onSendAnswered(const QString& toUserId, const QString& error) {
    const quint64 seq = answers_.answered(toUserId, error.isEmpty());

    // Taken: nothing of it is kept for a resend.
    if (error.isEmpty()) {
        if (seq == 0) return;
        for (auto it = recent_.begin(); it != recent_.end(); ++it) {
            if (it->seq != seq) continue;
            wipe(*it);
            recent_.erase(it);
            break;
        }
        return;
    }
    onDmMessageRejected(toUserId, error, seq);
}

void DmMessageController::onDmMessageRejected(const QString& toUserId, const QString& reason, quint64 seq) {
    qWarning() << "DM to" << toUserId << "rejected:" << reason;

    // The refused send when the answer can be matched; every recent one to that person when not.
    const auto refused = [&](const Outgoing& out) { return seq != 0 ? out.seq == seq : out.peer == toUserId; };

    // The devices changed under it: the lists fetched again, and what was refused sent once more
    // (an id already seen is dropped at the other end).
    if (reason == QLatin1String("DEVICES_CHANGED")) {
        const QString own = ownUserId();
        if (invalidateSessions_) {
            invalidateSessions_(toUserId);
            if (toUserId != own) invalidateSessions_(own);
        }

        QList<Outgoing> again;
        QList<Outgoing> failed;
        for (auto it = recent_.begin(); it != recent_.end();) {
            if (!refused(*it)) {
                ++it;
                continue;
            }
            if (it->resent) failed.append(*it);
            else {
                it->resent = true;
                again.append(*it);
            }
            it = recent_.erase(it);
        }
        for (const Outgoing& out : again) deliver(out);
        for (Outgoing& out : failed) fail(out, reason);
        return;
    }

    // Any other refusal of a send that is known: that one is not delivered, and the user is told why.
    // Not known (the server's answers are not matched): every recent send to the person, when no
    // device of theirs can be reached or this device is no longer on its own list.
    const bool unreachable = reason == QLatin1String("NO_DEVICES") || reason == QLatin1String("DEVICE_NOT_LINKED");
    if (seq != 0 || unreachable) {
        QList<Outgoing> failed;
        for (auto it = recent_.begin(); it != recent_.end();) {
            if (refused(*it)) {
                failed.append(*it);
                it = recent_.erase(it);
            } else {
                ++it;
            }
        }
        for (Outgoing& out : failed) fail(out, reason);
    }

    if (toUserId != session_->currentDmPeerId()) return;
    emit composerRefreshNeeded(toUserId);
}

// --- Edits and deletions ---
//
// A message lives on disk or in memory depending on the mode it was sent or
// received in, not the mode now, so both places are tried.

void DmMessageController::forgetImagesOf(const QString& peerUserId, const QString& authorUserId,
                                         const QString& messageId, bool release) {
    // An ephemeral message's files are on disk too, sealed, until this login ends.
    for (const Message& m : session_->ephemeralMessages(peerUserId)) {
        if (m.id() != messageId || QString::number(m.userId()) != authorUserId) continue;
        utils::AttachmentImages::instance().forget(utils::MessageMarkup::attachments(m.content()), release);
        utils::AttachmentFiles::instance().forget(utils::MessageMarkup::files(m.content()), release);
        return;
    }

    try {
        for (const auto& record : DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey())) {
            if (!record.event.isEmpty() || record.fromUserId != authorUserId || record.id != messageId) continue;
            utils::AttachmentImages::instance().forget(utils::MessageMarkup::attachments(record.plaintext), release);
            utils::AttachmentFiles::instance().forget(utils::MessageMarkup::files(record.plaintext), release);
            return;
        }
    } catch (const std::exception& e) {
        qWarning() << "Could not read DM history to remove a message's images:" << e.what();
    }
}

void DmMessageController::sendDmMessageEdit(const QString& toUserId, const QString& messageId, const QString& typed) {
    const QString newPlaintext = DmControl::stripTyped(typed);
    if (toUserId.isEmpty() || messageId.isEmpty() || newPlaintext.isEmpty() || session_->dmAccountId().isEmpty()) return;
    if (isClosed(toUserId)) return;

    const QString own = ownUserId();
    const bool keepOutgoing = dmconv::state(session_->dmAccountId(), toUserId, session_->dmMasterKey()).keepOutgoing;

    // The target's id is sealed with the text: a relay cannot aim the
    // edit at a different message than the one its author meant.
    Outgoing out;
    out.peer = toUserId;
    out.timestampMs = QDateTime::currentMSecsSinceEpoch();
    out.kind = OutgoingKind::Control;
    out.editOf = messageId;
    const bool unanswered = network::peer::isUnanswered(toUserId);
    if (unanswered) keepUnansweredHere(out);
    else out.sealedText = DmEnvelope::seal(keepOutgoing, DmEnvelope::newId(), DmControl::encodeEdit(messageId, newPlaintext));
    if (!unanswered && !deliver(out)) {
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmEditNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmEditNotSent.body"));
        return;
    }

    session_->updateEphemeralMessage(toUserId, messageId, [&](Message& m) {
        if (QString::number(m.userId()) != own) return;
        m.setContent(newPlaintext);
        m.setEdited(true);
        m.setEditedAt(QDateTime::currentDateTime());
    });

    // On disk only as a message sent now would be: a conversation that
    // keeps nothing any more does not have its new text written down.
    if (keepOutgoing
        && DmHistoryStore::editMessage(session_->dmAccountId(), toUserId, session_->dmMasterKey(), own, messageId, newPlaintext))
        emit messageEditKept(toUserId, messageId, newPlaintext);

    if (toUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->editMessage(messageId, newPlaintext);
}

void DmMessageController::sendDmMessageDelete(const QString& toUserId, const QString& messageId) {
    if (toUserId.isEmpty() || messageId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Sealed, so the other side knows it was this side that took it back.
    // Only sealed: a notice in clear would tell the server no more than that
    // a message was taken back, and nothing reads it.
    if (!sealAndSend(toUserId, DmControl::encodeDelete(messageId), QDateTime::currentMSecsSinceEpoch())) {
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
        return;
    }

    // Taken back perhaps before it was collected: the server's copy goes too.
    applyOwnDelete(toUserId, messageId, true);
}

void DmMessageController::applyOwnDelete(const QString& peerUserId, const QString& messageId, bool release) {
    if (messageId.isEmpty()) return;
    const QString own = ownUserId();
    session_->updateEphemeralMessage(peerUserId, messageId, [&own](Message& m) {
        if (QString::number(m.userId()) != own) return;
        m.setDeleted(true);
        m.setContent(QString());
    });

    forgetImagesOf(peerUserId, own, messageId, release);
    if (DmHistoryStore::deleteMessageRecord(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), own, messageId))
        emit messageRemovalKept(peerUserId, messageId);

    if (peerUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->deleteMessage(messageId);
}

bool DmMessageController::authoredBy(const QString& peerUserId, const QString& authorUserId, const QString& messageId) const {
    for (const Message& m : session_->ephemeralMessages(peerUserId))
        if (m.id() == messageId && m.userId() == network::peer::numericId(authorUserId)) return true;

    try {
        for (const auto& record : DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()))
            if (record.event.isEmpty() && record.fromUserId == authorUserId && record.id == messageId)
                return true;
    } catch (const std::exception& e) {
        qWarning() << "Could not read DM history to check a message's author:" << e.what();
    }

    return false;
}

bool DmMessageController::peerAuthored(const QString& peerUserId, const QString& messageId) const {
    return authoredBy(peerUserId, peerUserId, messageId);
}

bool DmMessageController::idTaken(const QString& peerUserId, const QString& messageId, bool* unreadable) const {
    if (unreadable) *unreadable = false;

    for (const Message& m : session_->ephemeralMessages(peerUserId))
        if (m.id() == messageId) return true;

    try {
        return DmHistoryStore::containsId(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), messageId);
    } catch (const std::exception& e) {
        // Nothing to compare with: the message is not written to that history
        // (the caller shows it as one that is not kept), and what it says is
        // not taken for an edit or a deletion either, since it names none.
        qWarning() << "Could not read DM history to check a message's id:" << e.what();
        if (unreadable) *unreadable = true;
        return unreadable == nullptr;
    }
}

void DmMessageController::noteUnreadableHistory(const QString& peerUserId) {
    if (unreadableNoticed_.contains(peerUserId)) return;
    unreadableNoticed_.insert(peerUserId);

    // Said after this returns: the notice runs its own event loop, and the message is not shown until it is over.
    const QString name = usernameForUserId(peerUserId);
    QPointer<DmMessageController> self(this);
    QTimer::singleShot(0, this, [self, name] {
        if (!self) return;
        self->prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmHistoryUnreadable.title"),
                             QCoreApplication::translate("DmMessageController", "messageBox.dmHistoryUnreadable.body").arg(name));
    });
}

void DmMessageController::noteKeepBit(const QString& peerUserId, bool peerKeeps, bool keepIncoming) {
    const int now = peerKeeps == keepIncoming ? 0 : (peerKeeps ? 1 : 2);
    int& shown = keepNotices_[peerUserId];
    if (now == shown) return;
    shown = now;
    if (now == 1) recordEvent(peerUserId, Event::PeerKeeps, false, false);
    else if (now == 2) recordEvent(peerUserId, Event::PeerKeepsNothing, false, false);
}

void DmMessageController::applyEdit(const QString& peerUserId, const QString& authorUserId, const QString& messageId,
                                    bool keepBit, const QString& body) {
    // Theirs to change, not ours: the other side of a conversation cannot
    // rewrite what this side said. A copy of one's own changes one's own.
    if (!authoredBy(peerUserId, authorUserId, messageId)) {
        qWarning() << "Ignoring a DM edit from" << authorUserId << "of a message it did not write";
        return;
    }

    // The sealed id is the one that counts; the frame's has to agree
    // with it. A new text that is itself a marker would smuggle one
    // past the author check.
    QString sealedId;
    QString newText;
    if (!DmControl::parseEdit(body, sealedId, newText) || sealedId != messageId || DmControl::isMarker(newText)) {
        qWarning() << "Ignoring a DM edit from" << authorUserId << "whose sealed target does not match";
        return;
    }

    session_->updateEphemeralMessage(peerUserId, messageId, [&](Message& m) {
        if (QString::number(m.userId()) != authorUserId) return;
        m.setContent(newText);
        m.setEdited(true);
        m.setEditedAt(QDateTime::currentDateTime());
    });

    // On disk only as a message received (or sent) now would be.
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
    const bool own = authorUserId == ownUserId();
    const bool keep = keepBit && (own ? state.keepOutgoing : state.keepIncoming);
    if (!own) noteKeepBit(peerUserId, keepBit, state.keepIncoming);
    if (keep && DmHistoryStore::editMessage(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), authorUserId, messageId, newText))
        emit messageEditKept(peerUserId, messageId, newText);

    if (peerUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->editMessage(messageId, newText);
}

void DmMessageController::applyPeerDelete(const QString& fromUserId, const QString& messageId) {
    if (session_->dmAccountId().isEmpty()) return;

    if (!peerAuthored(fromUserId, messageId)) {
        qWarning() << "Ignoring a DM delete from" << fromUserId << "of a message it did not write";
        return;
    }

    session_->updateEphemeralMessage(fromUserId, messageId, [&fromUserId](Message& m) {
        if (QString::number(m.userId()) != fromUserId) return;
        m.setDeleted(true);
        m.setContent(QString());
    });
    forgetImagesOf(fromUserId, fromUserId, messageId, false);
    if (DmHistoryStore::deleteMessageRecord(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), fromUserId, messageId))
        emit messageRemovalKept(fromUserId, messageId);

    if (fromUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->deleteMessage(messageId);
}

// --- Sync log (17d-2) ---

int DmMessageController::adoptSyncedMessages(const QString& peerUserId, const QList<SyncedMessage>& messages) {
    const QString account = session_->dmAccountId();
    const QString own = ownUserId();
    // Someone here, or on a linked server (a found person's, or an address nobody was found at, 17g-2b: the other
    // device's conversation is this one's alike).
    if (account.isEmpty() || messages.isEmpty() || !network::peer::isKey(peerUserId) || peerUserId == own) return 0;

    // A conversation another device has and this one not yet: it has it now, keeping history both ways.
    if (!dmconv::exists(account, peerUserId, own)) {
        try {
            DmConversationState::store(account, peerUserId, session_->dmMasterKey(), {});
        } catch (const std::exception& e) {
            qWarning() << "Sync: could not record the conversation with" << peerUserId << "-" << e.what();
            return 0;
        }
    }
    bool readable = true;
    const DmConversationState::State state = dmconv::state(account, peerUserId, session_->dmMasterKey(), &readable);
    if (!readable || !state.keepOutgoing || !state.keepIncoming) return 0;

    QVector<DmHistoryStore::MessageRecord> records;
    try {
        records = DmHistoryStore::load(account, peerUserId, session_->dmMasterKey());
    } catch (const std::exception& e) {
        qWarning() << "Sync: the history with" << peerUserId << "could not be read:" << e.what();
        return 0;
    }

    QSet<QString> held;
    for (const auto& r : records)
        if (r.event.isEmpty() && !r.id.isEmpty()) held.insert(r.id);

    // Oldest first, each once; then each goes in after the last record not later than it.
    QList<SyncedMessage> fresh;
    for (const SyncedMessage& m : messages) {
        if (m.id.isEmpty() || m.body.isEmpty() || held.contains(m.id)) continue;
        held.insert(m.id);
        fresh.append(m);
    }
    if (fresh.isEmpty()) return 0;
    std::stable_sort(fresh.begin(), fresh.end(), [](const SyncedMessage& a, const SyncedMessage& b) { return a.timestampMs < b.timestampMs; });
    if (records.size() + fresh.size() > DmHistoryStore::kMaxRecords) return 0;

    const bool newest = records.isEmpty() || fresh.last().timestampMs >= records.last().timestampMs;
    qsizetype at = records.size();
    for (qsizetype i = fresh.size() - 1; i >= 0; --i) {
        const SyncedMessage& m = fresh.at(i);
        while (at > 0 && records.at(at - 1).timestampMs > m.timestampMs) --at;

        DmHistoryStore::MessageRecord record;
        record.fromUserId = m.own ? own : peerUserId;
        record.toUserId = m.own ? peerUserId : own;
        record.plaintext = m.body;
        record.timestampMs = m.timestampMs;
        record.id = m.id;
        // Its place in the file is its place on screen: the arrival of the record before it.
        record.arrivedAtMs = at > 0 ? records.at(at - 1).arrivedAtMs : m.timestampMs;
        if (record.arrivedAtMs == 0) record.arrivedAtMs = 1;
        records.insert(at, record);
    }
    DmHistoryStore::replaceAll(account, peerUserId, session_->dmMasterKey(), records);

    // Their files are this device's to fetch, from the server's pinned copies.
    utils::AttachmentImages::instance().setDmAccount(account);
    utils::AttachmentFiles::instance().setDmAccount(account);
    for (const SyncedMessage& m : fresh) {
        for (const auto& image : utils::MessageMarkup::attachments(m.body)) utils::AttachmentImages::instance().collect(image, true);
        for (const auto& file : utils::MessageMarkup::files(m.body)) utils::AttachmentFiles::instance().collect(file, true);
    }

    if (newest) emit lastMessagePreviewChanged(peerUserId, previewOf(fresh.last().body), false);
    emit historyMerged(peerUserId);
    return static_cast<int>(fresh.size());
}

bool DmMessageController::adoptSyncedEdit(const QString& peerUserId, const QString& messageId, const QString& body) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || messageId.isEmpty() || body.isEmpty()) return false;

    QString author;
    try {
        for (const auto& r : DmHistoryStore::load(account, peerUserId, session_->dmMasterKey())) {
            if (!r.event.isEmpty() || r.id != messageId) continue;
            if (r.plaintext == body) return true;
            author = r.fromUserId;
            break;
        }
    } catch (const std::exception&) {
        return false;
    }
    if (author.isEmpty() || !DmHistoryStore::editMessage(account, peerUserId, session_->dmMasterKey(), author, messageId, body))
        return false;

    if (peerUserId == session_->currentDmPeerId()) uiController_->getMessageModel()->editMessage(messageId, body);
    return true;
}

bool DmMessageController::adoptSyncedRemoval(const QString& peerUserId, const QString& messageId) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || messageId.isEmpty()) return false;

    QString author;
    try {
        for (const auto& r : DmHistoryStore::load(account, peerUserId, session_->dmMasterKey())) {
            if (!r.event.isEmpty() || r.id != messageId) continue;
            author = r.fromUserId;
            break;
        }
    } catch (const std::exception&) {
        return false;
    }
    if (author.isEmpty()) return false;

    // The server's copies of its files are the sender's to take back, not this device's.
    forgetImagesOf(peerUserId, author, messageId, false);
    if (!DmHistoryStore::deleteMessageRecord(account, peerUserId, session_->dmMasterKey(), author, messageId)) return false;

    if (peerUserId == session_->currentDmPeerId()) uiController_->getMessageModel()->deleteMessage(messageId);
    return true;
}

bool DmMessageController::adoptSyncedPin(const QString& peerUserId, const QString& messageId, qint64 pinnedAtMs,
                                         const QString& pinnedBy) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || messageId.isEmpty() || pinnedAtMs < 0) return false;

    bool changed = false;
    try {
        changed = DmHistoryStore::setPinned(account, peerUserId, session_->dmMasterKey(), messageId, pinnedAtMs,
                                            pinnedAtMs > 0 ? pinnedBy : QString());
    } catch (const std::exception& e) {
        qWarning() << "Sync: a DM pin could not be applied:" << e.what();
        return false;
    }
    if (!changed) return false;

    if (peerUserId == session_->currentDmPeerId()) {
        const QDateTime at = pinnedAtMs > 0 ? QDateTime::fromMSecsSinceEpoch(pinnedAtMs) : QDateTime();
        uiController_->getMessageModel()->setPinned(messageId, at, network::peer::numericId(pinnedBy));
    }
    emit pinsChanged(peerUserId);
    return true;
}

} // namespace synapsys::controller
