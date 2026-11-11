#include "DmMessageController.h"
#include "src/model/Expressions.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QDateTime>
#include <QDebug>
#include <QPointer>
#include <QStandardItem>
#include <QTimer>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/DmSessionStore.h"
#include "src/network/DmHistoryStore.h"
#include "src/controllers/AppLockController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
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
using synapsys::crypto::DmMessageCrypto;
namespace DmControl = synapsys::utils::DmControl;
namespace DmEnvelope = synapsys::utils::DmEnvelope;

namespace synapsys::controller {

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
}

void DmMessageController::connectSignals() {
    connect(messageController_, &MessageController::dmMessageReceived,
        this, &DmMessageController::onDmMessageReceived);
    connect(messageController_, &MessageController::dmMessageRejected,
        this, &DmMessageController::onDmMessageRejected);
    connect(messageController_, &MessageController::dmMessageEditReceived,
        this, &DmMessageController::onDmMessageEditReceived);
}

QString DmMessageController::usernameForUserId(const QString& userId) const {
    // The roster keeps its members by id: a lookup, not a walk over every row.
    const QString name = uiController_->getUsersTreeModel()->usernameOf(userId.toULongLong());
    return name.isEmpty() ? userId : name;
}

QString DmMessageController::shownNameForUserId(const QString& userId) const {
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
    if (!DmSessionStore::exists(session_->dmAccountId(), peerUserId)) return false;
    try { return !DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).keepOutgoing; }
    catch (const std::exception&) { return false; }
}

bool DmMessageController::mayFetchPreviews(const QString& peerUserId) const {
    // Fails closed, as an export does: ephemeral either way, no session
    // stored yet, or one that cannot be read, and nothing is fetched.
    if (session_->dmAccountId().isEmpty() || !DmSessionStore::exists(session_->dmAccountId(), peerUserId)) return false;
    try { return !DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).ephemeral(); }
    catch (const std::exception&) { return false; }
}

// --- Events ---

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
        case Event::None:             break;
    }
    return {};
}

QString DmMessageController::eventName(Event event) {
    switch (event) {
        case Event::HistoryOff: return QStringLiteral("historyOff");
        case Event::HistoryOn:  return QStringLiteral("historyOn");
        case Event::Exported:   return QStringLiteral("exported");
        case Event::Pinned:     return QStringLiteral("pinned");
        case Event::Call:       return QStringLiteral("call");
        default:                return {};
    }
}

DmMessageController::Event DmMessageController::eventFromName(const QString& name) {
    if (name == QLatin1String("historyOff")) return Event::HistoryOff;
    if (name == QLatin1String("historyOn"))  return Event::HistoryOn;
    if (name == QLatin1String("exported"))   return Event::Exported;
    if (name == QLatin1String("pinned"))     return Event::Pinned;
    if (name == QLatin1String("call"))       return Event::Call;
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
    // Every DM is on this server until linked servers carry them.
    return { socketManager_->currentServerIdentityKey(), userId };
}

crypto::DmAddress DmMessageController::self() const {
    return here(QString::number(session_->user().userId()));
}

void DmMessageController::recordEvent(const QString& peerUserId, Event event, bool byMe, bool toDisk, const QString& target) {
    const QDateTime now = QDateTime::currentDateTime();
    const QString ownUserId = QString::number(session_->user().userId());
    const QString text = event == Event::Call ? callLineText(target, byMe, shownNameForUserId(peerUserId))
                                              : eventText(event, byMe, shownNameForUserId(peerUserId));

    // A notice of a pin leads to what was pinned; a call's line carries how it went.
    auto shown = [&] {
        Message m = divider(text, now);
        if (!target.isEmpty()) m.setKind(event == Event::Call ? QStringLiteral("call") : QStringLiteral("pin"), target);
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

bool DmMessageController::sendDmPin(const QString& peerUserId, const QString& messageId, bool pin) {
    if (peerUserId.isEmpty() || messageId.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
        sealAndSend(peerUserId, DmControl::encodePin(messageId, pin), QDateTime::currentMSecsSinceEpoch(), dmSession);
    } catch (const std::exception& e) {
        qWarning() << "Failed to send a DM pin to" << peerUserId << ":" << e.what();
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
        return false;
    }

    applyPin(peerUserId, messageId, pin, QString::number(session_->user().userId()));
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
            m.setPinned(pin ? now : QDateTime(), byUserId.toULongLong());
            changed = true;
        });
    }

    if (!changed) return false;

    const bool byMe = byUserId == QString::number(session_->user().userId());
    if (pin) recordEvent(peerUserId, Event::Pinned, byMe, onDisk, messageId);
    if (peerUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->setPinned(messageId, pin ? now : QDateTime(), byUserId.toULongLong());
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

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
        sealAndSend(peerUserId, DmControl::encodeReaction(messageId, key, on), QDateTime::currentMSecsSinceEpoch(), dmSession);
    } catch (const std::exception& e) {
        qWarning() << "Failed to send a DM reaction to" << peerUserId << ":" << e.what();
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
    return tr("label.callLine");
}

bool DmMessageController::sendCallSignal(const QString& peerUserId, const QJsonObject& signal) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
        sealAndSend(peerUserId, DmControl::encodeCall(signal), QDateTime::currentMSecsSinceEpoch(), dmSession);
        return true;
    } catch (const std::exception& e) {
        qWarning() << "Failed to send a call signal to" << peerUserId << ":" << e.what();
        return false;
    }
}

void DmMessageController::recordCall(const QString& peerUserId, const QString& outcome, bool byMe) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Kept as the conversation keeps its messages: only when both sides keep them.
    bool keep = false;
    try {
        const DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
        keep = dmSession.keepOutgoing && dmSession.keepIncoming;
    } catch (const std::exception&) {
    }
    recordEvent(peerUserId, Event::Call, byMe, keep, outcome);

    // A missed call shows in the list as anything new does.
    const QString line = callLineText(outcome, byMe, shownNameForUserId(peerUserId));
    emit lastMessagePreviewChanged(peerUserId, line, outcome == QLatin1String("missed") && peerUserId != session_->currentDmPeerId());
}

// --- Sending ---

void DmMessageController::sealAndSend(const QString& toUserId, const QString& body, qint64 timestampMs,
                                      DmSessionStore::Session& dmSession, const QString& messageId) {
    crypto::DmRatchet::Header header;
    QByteArray messageKey = crypto::DmRatchet::nextSendingKey(dmSession.ratchet, header);

    // Written back before the message goes out. A chain step taken in memory and
    // lost to a crash would be taken again, using one key for two messages.
    DmSessionStore::store(session_->dmAccountId(), toUserId, session_->dmMasterKey(), dmSession);

    // Whether this side keeps it, and which message it is, sealed with it.
    const QString sealed = DmEnvelope::seal(dmSession.keepOutgoing,
                                            messageId.isEmpty() ? DmEnvelope::newId() : messageId, body);
    DmMessageCrypto::Encrypted enc = DmMessageCrypto::encrypt(
        messageKey, sealed, self(), here(toUserId), timestampMs, header
    );
    sodium_memzero(messageKey.data(), messageKey.size());

    socketManager_->sendDmMessage(toUserId, enc.ciphertext, enc.nonce, timestampMs, header);
}

bool DmMessageController::sendControl(const QString& toUserId, DmControl::Kind kind,
                                      const std::function<void(DmSessionStore::Session&)>& change) {
    if (toUserId.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), toUserId, session_->dmMasterKey());
        sealAndSend(toUserId, DmControl::encode(kind), QDateTime::currentMSecsSinceEpoch(), dmSession);

        // After the marker: everything this side sends from now on follows it.
        if (change) {
            change(dmSession);
            DmSessionStore::store(session_->dmAccountId(), toUserId, session_->dmMasterKey(), dmSession);
        }
        return true;
    } catch (const std::exception& e) {
        qWarning() << "Failed to send a DM control marker to" << toUserId << ":" << e.what();
        return false;
    }
}

bool DmMessageController::sendEndMarker(const QString& peerUserId) {
    return sendControl(peerUserId, DmControl::Kind::End);
}

bool DmMessageController::sendDmMessage(const QString& toUserId, const QString& typed) {
    // What is typed can never pass for a marker.
    const QString plaintext = DmControl::stripTyped(typed);
    if (toUserId.isEmpty() || plaintext.isEmpty() || session_->dmAccountId().isEmpty()) return false;

    utils::AttachmentImages::instance().setDmAccount(session_->dmAccountId());
    utils::AttachmentFiles::instance().setDmAccount(session_->dmAccountId());

    QString ownUserId = QString::number(session_->user().userId());

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), toUserId, session_->dmMasterKey());
        qint64 timestampMs = QDateTime::currentMSecsSinceEpoch();
        const QString messageId = DmEnvelope::newId();

        sealAndSend(toUserId, plaintext, timestampMs, dmSession, messageId);

        Message msg(session_->user().username(), plaintext, QDateTime::fromMSecsSinceEpoch(timestampMs));
        msg.setId(messageId);
        msg.setUserId(session_->user().userId());

        if (!dmSession.keepOutgoing) {
            session_->appendEphemeralMessage(toUserId, msg);
        } else {
            DmHistoryStore::MessageRecord record{ ownUserId, toUserId, plaintext, timestampMs };
            record.id = messageId;
            DmHistoryStore::appendMessage(session_->dmAccountId(), toUserId, session_->dmMasterKey(), record);
        }

        emit lastMessagePreviewChanged(toUserId, previewOf(plaintext), false);

        if (toUserId == session_->currentDmPeerId()) {
            uiController_->getMessageModel()->addMessage(msg);
        }
        return true;
    } catch (const std::exception& e) {
        qWarning() << "Failed to send DM to" << toUserId << ":" << e.what();
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
        return false;
    }
}

// --- History mode ---

namespace {
    namespace Mode = synapsys::utils::DmHistoryMode;

    Mode::State stateOf(const DmSessionStore::Session& s) { return { s.keepOutgoing, s.keepIncoming, s.agreedMode }; }

    void assign(DmSessionStore::Session& s, const Mode::State& m) {
        s.keepOutgoing = m.keepOutgoing;
        s.keepIncoming = m.keepIncoming;
        s.agreedMode   = m.agreed;
    }
}

bool DmMessageController::applyStep(const QString& peerUserId, const Mode::Step& step) {
    if (step.send != DmControl::Kind::None) {
        const bool sent = sendControl(peerUserId, step.send, [&step](DmSessionStore::Session& s) {
            Mode::State m = stateOf(s);
            Mode::afterSend(m, step);
            assign(s, m);
        });
        if (!sent) return false;
    }

    if (step.event != Event::None) recordEvent(peerUserId, step.event, step.byMe, step.toDisk);

    if (step.outgoingAfter) {
        try { emit historyModeChanged(peerUserId, DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).ephemeral()); }
        catch (const std::exception&) {}
    }
    return true;
}

void DmMessageController::requestHistoryMode(const QString& peerUserId, bool keep) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    DmSessionStore::Session dmSession;
    try { dmSession = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()); }
    catch (const std::exception&) { return; }

    const Mode::Step step = Mode::request(stateOf(dmSession), keep);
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
    bool keptOnDisk = false;
    try {
        const auto s = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
        keptOnDisk = s.keepOutgoing && s.keepIncoming;
    } catch (const std::exception&) { return false; }

    if (!sendControl(peerUserId, DmControl::Kind::Exported)) return false;
    recordEvent(peerUserId, Event::Exported, true, keptOnDisk);
    return true;
}

void DmMessageController::onControl(const QString& fromUserId, DmControl::Kind kind, DmSessionStore::Session& s) {
    // What the marker itself changes, written back with the ratchet step.
    Mode::State state = stateOf(s);
    const bool wasEphemeral = s.ephemeral();
    const Mode::Step step = Mode::received(state, kind);
    assign(s, state);
    DmSessionStore::storeLater(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), s);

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

    DmSessionStore::Session now;
    try { now = DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()); }
    catch (const std::exception&) { return; }
    applyStep(peerUserId, yes ? Mode::agree(stateOf(now), keep) : Mode::decline(keep));
}

// --- Receiving ---

void DmMessageController::onDmMessageReceived(
    const QString& fromUserId, const crypto::DmRatchet::Header& header,
    const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs)
{
    if (session_->dmAccountId().isEmpty()) return;

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), fromUserId, session_->dmMasterKey());

        QByteArray messageKey = crypto::DmRatchet::receivingKey(dmSession.ratchet, header);
        QString plaintext = DmMessageCrypto::decrypt(
            messageKey, ciphertext, nonce,
            here(fromUserId), self(), timestampMs, header
        );
        sodium_memzero(messageKey.data(), messageKey.size());

        // Only now: receivingKey may have ratcheted and banked skipped keys, and none
        // of that should survive a message that turned out to be forged.
        crypto::DmRatchet::consumeSkipped(dmSession.ratchet, header);

        std::optional<DmEnvelope::Opened> opened = DmEnvelope::open(plaintext);
        sodium_memzero(plaintext.data(), static_cast<size_t>(plaintext.size()) * sizeof(QChar));
        if (!opened) {
            // The ratchet step was real and is kept; the message, which says
            // neither whether its sender keeps it nor which it is, is not.
            DmSessionStore::storeLater(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), dmSession);
            qWarning() << "Dropping a DM from" << fromUserId << "that has no envelope";
            return;
        }

        plaintext = opened->body;

        if (DmControl::isMarker(plaintext)) {
            const DmControl::Kind kind = DmControl::parse(plaintext);
            if (kind == DmControl::Kind::Delete) {
                DmSessionStore::storeLater(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), dmSession);
                applyPeerDelete(fromUserId, DmControl::deleteTarget(plaintext));
                return;
            }

            // Either side may pin either side's message; the one named has to be in the conversation.
            if (kind == DmControl::Kind::Pin || kind == DmControl::Kind::Unpin) {
                DmSessionStore::storeLater(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), dmSession);
                applyPin(fromUserId, DmControl::pinTarget(plaintext), kind == DmControl::Kind::Pin, fromUserId);
                return;
            }

            // Either side may react to either side's message, as the sender, never as anyone else.
            if (kind == DmControl::Kind::React || kind == DmControl::Kind::Unreact) {
                DmSessionStore::storeLater(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), dmSession);
                QString id, key;
                bool on = false;
                if (DmControl::parseReaction(plaintext, id, key, on))
                    applyReaction(fromUserId, id, key, on, fromUserId.toULongLong());
                return;
            }

            // A ring, an answer, a refusal or an end: DmCallController's.
            if (kind == DmControl::Kind::Call) {
                DmSessionStore::storeLater(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), dmSession);
                QJsonObject signal;
                if (DmControl::parseCall(plaintext, signal)) emit callSignalReceived(fromUserId, signal, timestampMs);

                // A ring carries the call's key: both copies of its text are
                // overwritten, the second once it is the only holder.
                for (QString* text : { &plaintext, &opened->body }) {
                    if (text->isEmpty()) continue;
                    text->detach();
                    sodium_memzero(text->data(), static_cast<size_t>(text->size()) * sizeof(QChar));
                    text->clear();
                }
                return;
            }

            if (kind == DmControl::Kind::End) {
                // The ratchet step is not written back: the session is going.
                emit sessionEndedByPeer(fromUserId);
                return;
            }

            onControl(fromUserId, kind, dmSession);
            return;
        }

        DmSessionStore::storeLater(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), dmSession);

        // An id already in the conversation, either side's, can only be
        // there to aim an edit or a deletion at the other message.
        bool historyUnreadable = false;
        if (idTaken(fromUserId, opened->id, &historyUnreadable)) {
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
        const bool keep = opened->keep && dmSession.keepIncoming && !historyUnreadable;
        noteKeepBit(fromUserId, opened->keep, dmSession.keepIncoming);

        QString displayName = usernameForUserId(fromUserId);
        Message msg(displayName, plaintext, QDateTime::fromMSecsSinceEpoch(timestampMs));
        msg.setId(opened->id);
        msg.setUserId(fromUserId.toULongLong());

        if (!keep) {
            session_->appendEphemeralMessage(fromUserId, msg);
        } else {
            DmHistoryStore::MessageRecord record{ fromUserId, QString::number(session_->user().userId()), plaintext, timestampMs };
            record.id = opened->id;
            DmHistoryStore::appendMessage(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), record);
        }

        // Collected now, whether or not anyone is looking: the server keeps a
        // DM file only until its recipient has it.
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
        if (!seen) emit directMessageArrived(fromUserId, displayName);

        if (isActive) {
            UiMessageModel* model = uiController_->getMessageModel();
            model->addMessage(msg);
            // Open behind another window: the line goes above the first that came meanwhile.
            if (!seen && !model->hasNewMessages()) model->setNewMessagesLine(msg.id());
        }
    } catch (const std::exception& e) {
        qWarning() << "Failed to decrypt DM from" << fromUserId << ":" << e.what();
    }
}

void DmMessageController::onDmMessageRejected(const QString& toUserId, const QString& reason) {
    qWarning() << "DM to" << toUserId << "rejected:" << reason;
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

    QString ownUserId = QString::number(session_->user().userId());

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), toUserId, session_->dmMasterKey());
        qint64 editTimestampMs = QDateTime::currentMSecsSinceEpoch();

        // An edit is a message like any other as far as the ratchet is
        // concerned: its own chain step, its own key.
        crypto::DmRatchet::Header header;
        QByteArray messageKey = crypto::DmRatchet::nextSendingKey(dmSession.ratchet, header);

        DmSessionStore::store(session_->dmAccountId(), toUserId, session_->dmMasterKey(), dmSession);

        // The target's id is sealed with the text: a relay cannot aim the
        // edit at a different message than the one its author meant.
        DmMessageCrypto::Encrypted enc = DmMessageCrypto::encrypt(
            messageKey, DmEnvelope::seal(dmSession.keepOutgoing, DmEnvelope::newId(), DmControl::encodeEdit(messageId, newPlaintext)),
            here(ownUserId), here(toUserId), editTimestampMs, header);
        sodium_memzero(messageKey.data(), messageKey.size());

        socketManager_->sendDmMessageEdit(toUserId, messageId, enc.ciphertext, enc.nonce, editTimestampMs, header);

        session_->updateEphemeralMessage(toUserId, messageId, [&](Message& m) {
            if (QString::number(m.userId()) != ownUserId) return;
            m.setContent(newPlaintext);
            m.setEdited(true);
            m.setEditedAt(QDateTime::currentDateTime());
        });

        // On disk only as a message sent now would be: a conversation that
        // keeps nothing any more does not have its new text written down.
        if (dmSession.keepOutgoing)
            DmHistoryStore::editMessage(session_->dmAccountId(), toUserId, session_->dmMasterKey(), ownUserId, messageId, newPlaintext);

        if (toUserId == session_->currentDmPeerId())
            uiController_->getMessageModel()->editMessage(messageId, newPlaintext);
    } catch (const std::exception& e) {
        qWarning() << "Failed to send DM edit to" << toUserId << ":" << e.what();
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmEditNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmEditNotSent.body"));
    }
}

void DmMessageController::sendDmMessageDelete(const QString& toUserId, const QString& messageId) {
    if (toUserId.isEmpty() || messageId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    // Sealed, so the other side knows it was this side that took it back.
    // Only sealed: a notice in clear would tell the server no more than that
    // a message was taken back, and nothing reads it.
    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), toUserId, session_->dmMasterKey());
        sealAndSend(toUserId, DmControl::encodeDelete(messageId), QDateTime::currentMSecsSinceEpoch(), dmSession);
    } catch (const std::exception& e) {
        qWarning() << "Failed to send a DM deletion to" << toUserId << ":" << e.what();
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
        return;
    }

    const QString ownUserId = QString::number(session_->user().userId());
    session_->updateEphemeralMessage(toUserId, messageId, [&ownUserId](Message& m) {
        if (QString::number(m.userId()) != ownUserId) return;
        m.setDeleted(true);
        m.setContent(QString());
    });

    // Taken back perhaps before it was collected: the server's copy goes too.
    forgetImagesOf(toUserId, ownUserId, messageId, true);
    DmHistoryStore::deleteMessageRecord(session_->dmAccountId(), toUserId, session_->dmMasterKey(), ownUserId, messageId);

    if (toUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->deleteMessage(messageId);
}

bool DmMessageController::peerAuthored(const QString& peerUserId, const QString& messageId) const {
    for (const Message& m : session_->ephemeralMessages(peerUserId))
        if (m.id() == messageId && m.userId() == peerUserId.toULongLong()) return true;

    try {
        for (const auto& record : DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()))
            if (record.event.isEmpty() && record.fromUserId == peerUserId && record.id == messageId)
                return true;
    } catch (const std::exception& e) {
        qWarning() << "Could not read DM history to check a message's author:" << e.what();
    }

    return false;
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

void DmMessageController::onDmMessageEditReceived(const QString& fromUserId, const QString& messageId,
                                                   const crypto::DmRatchet::Header& header,
                                                   const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs) {
    if (session_->dmAccountId().isEmpty()) return;

    // Theirs to change, not ours: the other side of a conversation cannot
    // rewrite what this side said.
    if (!peerAuthored(fromUserId, messageId)) {
        qWarning() << "Ignoring a DM edit from" << fromUserId << "of a message it did not write";
        return;
    }

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), fromUserId, session_->dmMasterKey());

        QByteArray messageKey = crypto::DmRatchet::receivingKey(dmSession.ratchet, header);
        QString plaintext = DmMessageCrypto::decrypt(messageKey, ciphertext, nonce,
            here(fromUserId), self(), timestampMs, header);
        sodium_memzero(messageKey.data(), messageKey.size());

        crypto::DmRatchet::consumeSkipped(dmSession.ratchet, header);
        DmSessionStore::storeLater(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), dmSession);

        // The sealed id is the one that counts; the frame's has to agree
        // with it. A new text that is itself a marker would smuggle one
        // past the author check.
        const std::optional<DmEnvelope::Opened> opened = DmEnvelope::open(plaintext);
        QString sealedId;
        QString newText;
        if (!opened || !DmControl::parseEdit(opened->body, sealedId, newText) || sealedId != messageId || DmControl::isMarker(newText)) {
            qWarning() << "Ignoring a DM edit from" << fromUserId << "whose sealed target does not match";
            return;
        }
        plaintext = newText;

        session_->updateEphemeralMessage(fromUserId, messageId, [&](Message& m) {
            if (QString::number(m.userId()) != fromUserId) return;
            m.setContent(plaintext);
            m.setEdited(true);
            m.setEditedAt(QDateTime::currentDateTime());
        });

        // On disk only as a message received now would be: kept if the
        // sender keeps it and this side keeps what it is sent. Otherwise the
        // new text is shown and not written down.
        const bool keep = opened->keep && dmSession.keepIncoming;
        noteKeepBit(fromUserId, opened->keep, dmSession.keepIncoming);
        if (keep)
            DmHistoryStore::editMessage(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), fromUserId, messageId, plaintext);

        if (fromUserId == session_->currentDmPeerId())
            uiController_->getMessageModel()->editMessage(messageId, plaintext);
    } catch (const std::exception& e) {
        qWarning() << "Failed to decrypt DM edit from" << fromUserId << ":" << e.what();
    }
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
    DmHistoryStore::deleteMessageRecord(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), fromUserId, messageId);

    if (fromUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->deleteMessage(messageId);
}

} // namespace synapsys::controller
