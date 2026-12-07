#include "DmHistoryAgreement.h"
#include "DmMessageController.h"
#include "DmNames.h"

#include <QCoreApplication>
#include <QDebug>
#include <QTimer>

#include "src/session/ClientSession.h"
#include "src/controllers/session/AppLockController.h"
#include "src/controllers/core/UiController.h"
#include "src/store/dm/DmConversations.h"

using synapsys::network::DmConversationState;
namespace DmControl = synapsys::utils::DmControl;
namespace Mode = synapsys::utils::DmHistoryMode;

namespace synapsys::controller {

namespace {
    Mode::State stateOf(const DmConversationState::State& s) { return { s.keepOutgoing, s.keepIncoming, s.agreedMode }; }

    void assign(DmConversationState::State& s, const Mode::State& m) {
        s.keepOutgoing = m.keepOutgoing;
        s.keepIncoming = m.keepIncoming;
        s.agreedMode   = m.agreed;
    }
}

bool DmHistoryAgreement::applyStep(const QString& peerUserId, const Mode::Step& step) {
    if (step.send != DmControl::Kind::None) {
        const bool sent = owner_.sendControl(peerUserId, step.send, [&step](DmConversationState::State& s) {
            Mode::State m = stateOf(s);
            Mode::afterSend(m, step);
            assign(s, m);
        });
        if (!sent) return false;
    }

    if (step.event != Mode::Event::None) owner_.events_.record(peerUserId, step.event, step.byMe, step.toDisk);

    if (step.outgoingAfter)
        emit modeChanged(peerUserId, dmconv::state(owner_.session_->dmAccountId(), peerUserId, owner_.session_->dmMasterKey()).ephemeral());
    return true;
}

void DmHistoryAgreement::request(const QString& peerUserId, bool keep) {
    if (peerUserId.isEmpty() || owner_.session_->dmAccountId().isEmpty()) return;

    bool readable = true;
    const DmConversationState::State state = dmconv::state(owner_.session_->dmAccountId(), peerUserId, owner_.session_->dmMasterKey(), &readable);
    if (!readable) return;

    const Mode::Step step = Mode::request(stateOf(state), keep);
    if (step.pending) {
        owner_.prompts_->info(QCoreApplication::translate("DmMessageController", "messageBox.historyRequestPending.title"),
                              QCoreApplication::translate("DmMessageController", "messageBox.historyRequestPending.body")
                                  .arg(dmnames::shown(peerUserId, owner_.uiController_->getUsersTreeModel())));
        return;
    }

    if (step.send == DmControl::Kind::None) return;
    if (!applyStep(peerUserId, step))
        owner_.prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
                              QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
}

bool DmHistoryAgreement::sendExportNotice(const QString& peerUserId) {
    bool readable = true;
    dmconv::state(owner_.session_->dmAccountId(), peerUserId, owner_.session_->dmMasterKey(), &readable);
    if (!readable || !owner_.sendControl(peerUserId, DmControl::Kind::Exported)) return false;
    owner_.events_.recordKept(peerUserId, Mode::Event::Exported, true);
    return true;
}

void DmHistoryAgreement::write(const QString& peerUserId, const DmConversationState::State& state) {
    try {
        DmConversationState::store(owner_.session_->dmAccountId(), peerUserId, owner_.session_->dmMasterKey(), state);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the agreement with" << peerUserId << "-" << e.what();
    }
}

void DmHistoryAgreement::onMarker(const QString& fromUserId, DmControl::Kind kind) {
    // What the marker itself changes, written down at once.
    bool readable = true;
    DmConversationState::State s = dmconv::state(owner_.session_->dmAccountId(), fromUserId, owner_.session_->dmMasterKey(), &readable);
    if (!readable) return;

    Mode::State state = stateOf(s);
    const bool wasEphemeral = s.ephemeral();
    const Mode::Step step = Mode::received(state, kind);
    assign(s, state);
    write(fromUserId, s);

    const QString peerName = dmnames::shown(fromUserId, owner_.uiController_->getUsersTreeModel());
    if (step.event == Mode::Event::RequestedOn || step.event == Mode::Event::RequestedOff || step.event == Mode::Event::Exported)
        emit owner_.lastMessagePreviewChanged(fromUserId, DmEventLog::eventText(step.event, false, peerName),
                                              fromUserId != owner_.session_->currentDmPeerId());

    if (!step.ask) {
        applyStep(fromUserId, step);
        if (s.ephemeral() != wasEphemeral && !step.outgoingAfter) emit modeChanged(fromUserId, s.ephemeral());
        return;
    }

    const bool keep = step.askKeep;
    const QString accountId = owner_.session_->dmAccountId();

    // One question at a time per person: a request that comes while one is
    // queued, open or held is not recorded or asked again.
    if (asked_.contains(keyOf(accountId, fromUserId))) {
        qInfo() << "DM history request from" << fromUserId << "while one is still being asked; dropped";
        return;
    }

    // Turned down a moment ago: answered the same way, without a question
    // and without another line in the conversation.
    const auto declined = declined_.constFind(keyOf(accountId, fromUserId, Mode::modeName(keep)));
    if (declined != declined_.constEnd() && !declined->hasExpired(kDeclinedAskedAgainMs)) {
        Mode::Step quiet;
        quiet.send = keep ? DmControl::Kind::DeclinedOn : DmControl::Kind::DeclinedOff;
        applyStep(fromUserId, quiet);
        return;
    }

    owner_.events_.record(fromUserId, step.event, false, false);
    asked_.insert(keyOf(accountId, fromUserId));

    // Asked after this returns: the prompt runs its own event loop, and more
    // of this conversation may arrive while it is open.
    QTimer::singleShot(0, this, [this, fromUserId, keep] { ask(fromUserId, keep); });
}

void DmHistoryAgreement::takeOwn(const QString& peerUserId, DmControl::Kind kind) {
    if (kind == DmControl::Kind::Exported) {
        owner_.events_.recordKept(peerUserId, Mode::Event::Exported, true);
        return;
    }

    bool readable = true;
    DmConversationState::State s = dmconv::state(owner_.session_->dmAccountId(), peerUserId, owner_.session_->dmMasterKey(), &readable);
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
    write(peerUserId, s);
    if (s.ephemeral() != wasEphemeral) emit modeChanged(peerUserId, s.ephemeral());
}

void DmHistoryAgreement::ask(const QString& peerUserId, bool keep) {
    const QString accountId = owner_.session_->dmAccountId();
    if (accountId.isEmpty()) return;

    // Held while the lock is up, once per person: a second marker from the
    // same peer meanwhile only changes what is asked.
    auto hold = [&] {
        const bool queued = held_.contains(peerUserId);
        held_[peerUserId] = { accountId, keep };
        if (queued) return;

        qInfo() << "DM history question from" << peerUserId << "held until the app lock is closed";
        AppLockController::whenUnlocked(this, [this, peerUserId] {
            const auto held = held_.take(peerUserId);
            if (held.accountId.isEmpty() || held.accountId != owner_.session_->dmAccountId()) {
                asked_.remove(keyOf(held.accountId, peerUserId));
                return;
            }
            ask(peerUserId, held.keep);
        });
    };

    if (AppLockController::isLocked()) {
        hold();
        return;
    }

    // A question names the person by username, which nobody else can wear.
    const QString askedBy = dmnames::onServer(peerUserId, owner_.uiController_->getUsersTreeModel());
    const bool yes = owner_.prompts_->confirm(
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
    asked_.remove(keyOf(accountId, peerUserId));
    if (!yes) declined_[keyOf(accountId, peerUserId, Mode::modeName(keep))].start();

    bool readable = true;
    const DmConversationState::State now = dmconv::state(owner_.session_->dmAccountId(), peerUserId, owner_.session_->dmMasterKey(), &readable);
    if (!readable) return;
    applyStep(peerUserId, yes ? Mode::agree(stateOf(now), keep) : Mode::decline(keep));
}

void DmHistoryAgreement::noteKeepBit(const QString& peerUserId, bool peerKeeps, bool keepIncoming) {
    const int now = peerKeeps == keepIncoming ? 0 : (peerKeeps ? 1 : 2);
    int& shown = keepNotices_[peerUserId];
    if (now == shown) return;
    shown = now;
    if (now == 1) owner_.events_.record(peerUserId, Mode::Event::PeerKeeps, false, false);
    else if (now == 2) owner_.events_.record(peerUserId, Mode::Event::PeerKeepsNothing, false, false);
}

}
