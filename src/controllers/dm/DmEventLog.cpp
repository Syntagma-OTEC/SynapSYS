#include "DmEventLog.h"
#include "DmNames.h"

#include <QCoreApplication>

#include "src/session/ClientSession.h"
#include "src/controllers/core/UiController.h"
#include "src/store/dm/DmConversations.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/ui/chat/UiMessageModel.h"

using synapsys::model::Message;
using synapsys::network::DmHistoryStore;
using synapsys::network::DmConversationState;

namespace synapsys::controller {

QString DmEventLog::eventText(Event event, bool byMe, const QString& peerName) {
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

QString DmEventLog::eventName(Event event) {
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

QString DmEventLog::deviceChangeOf(Event event) {
    if (event == Event::DeviceAdded) return QStringLiteral("added");
    if (event == Event::DeviceRemoved) return QStringLiteral("removed");
    return {};
}

DmEventLog::Event DmEventLog::eventFromName(const QString& name) {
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

Message DmEventLog::divider(const QString& text, const QDateTime& when) {
    // Unique even for two events in one millisecond: the list finds rows by id.
    static quint64 serial = 0;
    Message m(QString(), text, when);
    m.setId(QStringLiteral("divider-%1-%2").arg(when.toMSecsSinceEpoch()).arg(++serial));
    return m;
}

QString DmEventLog::callLineText(const QString& outcome, bool byMe, const QString& peerName) {
    auto tr = [](const char* key) { return QCoreApplication::translate("DmMessageController", key); };
    if (outcome.startsWith(QLatin1String("ended:"))) {
        const qint64 seconds = outcome.mid(6).toLongLong();
        return seconds < 60 ? tr("label.callLineShort") : tr("label.callLineMinutes").arg(seconds / 60);
    }
    if (outcome == QLatin1String("missed")) return tr("label.callLineMissed").arg(peerName);
    if (outcome == QLatin1String("declined")) return byMe ? tr("label.callLineDeclinedByMe").arg(peerName)
                                                          : tr("label.callLineDeclinedByPeer").arg(peerName);
    if (outcome == QLatin1String("noanswer")) return tr("label.callLineNoAnswer").arg(peerName);

    // A ring from a linked server's person this server could not take: their server named, as it was then.
    if (outcome.startsWith(QLatin1String("unavailable:"))) {
        const QString server = outcome.mid(12).left(64);
        return tr("label.callLineUnavailable").arg(server.isEmpty() ? QCoreApplication::translate("DmCallController", "label.callTheirServer")
                                                                    : server);
    }
    return tr("label.callLine");
}

Message DmEventLog::line(Event event, bool byMe, const QString& peerName, const QString& target, const QDateTime& when) {
    // A server's key change names the server (its alias, in target), not the person.
    const QString text = event == Event::Call ? callLineText(target, byMe, peerName)
                       : event == Event::ServerKeyChanged ? eventText(event, byMe, target)
                                                          : eventText(event, byMe, peerName);

    // A notice of a pin leads to what was pinned; a call's line carries how it went; a device line, which way.
    Message m = divider(text, when);
    if (!target.isEmpty() && event != Event::ServerKeyChanged)
        m.setKind(event == Event::Call ? QStringLiteral("call") : QStringLiteral("pin"), target);
    if (const QString change = deviceChangeOf(event); !change.isEmpty()) m.setKind(QStringLiteral("device"), change);
    return m;
}

void DmEventLog::record(const QString& peerUserId, Event event, bool byMe, bool toDisk, const QString& target) {
    const QDateTime now = QDateTime::currentDateTime();
    const QString ownUserId = QString::number(session_->user().userId());
    const QString peerName = dmnames::shown(peerUserId, ui_->getUsersTreeModel());

    if (toDisk && !eventName(event).isEmpty()) {
        DmHistoryStore::MessageRecord record;
        record.fromUserId  = byMe ? ownUserId : peerUserId;
        record.toUserId    = byMe ? peerUserId : ownUserId;
        record.timestampMs = now.toMSecsSinceEpoch();
        record.event       = eventName(event);
        record.plaintext   = target;
        DmHistoryStore::appendMessage(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), record);
    } else {
        session_->appendEphemeralMessage(peerUserId, line(event, byMe, peerName, target, now));
    }

    if (peerUserId == session_->currentDmPeerId())
        ui_->getMessageModel()->addMessage(line(event, byMe, peerName, target, now));
}

void DmEventLog::recordKept(const QString& peerUserId, Event event, bool byMe, const QString& target) {
    if (peerUserId.isEmpty() || session_->dmAccountId().isEmpty()) return;
    const DmConversationState::State state = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey());
    record(peerUserId, event, byMe, state.keepOutgoing && state.keepIncoming, target);
}

void DmEventLog::recordDeviceChange(const QString& peerUserId, bool added, bool removed) {
    if (added) recordKept(peerUserId, Event::DeviceAdded);
    if (removed) recordKept(peerUserId, Event::DeviceRemoved);
}

}
