#include "DmOwnDevices.h"
#include "DmMessageController.h"

#include <QDebug>

#include "src/session/ClientSession.h"
#include "src/model/Ids.h"
#include "src/store/PlexusPeersStore.h"
#include "src/store/AttachmentFiles.h"
#include "src/store/AttachmentImages.h"
#include "src/store/dm/DmConversations.h"
#include "src/vault/AccountKeys.h"
#include "src/crypto/DeviceIdentity.h"
#include "src/content/MessageMarkup.h"
#include "src/controllers/core/UiController.h"
#include "src/ui/chat/UiMessageModel.h"

using synapsys::network::DmHistoryStore;
namespace DmControl = synapsys::utils::DmControl;

namespace synapsys::controller {

bool DmOwnDevices::send(const QString& marker) {
    if (marker.isEmpty() || owner_.session_->dmAccountId().isEmpty()) return false;
    return owner_.sealAndSend(owner_.ownUserId(), marker, QDateTime::currentMSecsSinceEpoch(), DmMessageController::OutgoingKind::Own);
}

void DmOwnDevices::onControl(const QString& body, const QString& fromDeviceId) {
    switch (DmControl::parse(body)) {
        case DmControl::Kind::RequestAnswered: {
            QString peer;
            bool accepted = false;
            if (DmControl::parseRequestAnswered(body, peer, accepted)) emit requestAnsweredElsewhere(peer, accepted);
            return;
        }
        case DmControl::Kind::PeerPending: {
            // Another device of one's own sent a request to a linked server's person, or it ended there.
            QString peer;
            bool pending = false;
            if (DmControl::parsePeerPending(body, peer, pending)) emit remotePendingElsewhere(peer, pending);
            return;
        }
        case DmControl::Kind::RequestCanceled: {
            // Another device of one's own canceled a request it sent: gone here too, nothing sent from here.
            QString peer;
            if (DmControl::parseRequestCanceled(body, peer)) emit requestCanceledElsewhere(peer);
            return;
        }
        case DmControl::Kind::PeerName: {
            // A linked server's person's username, as a lookup on another device of one's own gave it.
            QString peer, name;
            if (DmControl::parsePeerName(body, peer, name)) network::PlexusPeersStore::instance().noteName(peer, name);
            return;
        }
        case DmControl::Kind::DeviceName: {
            QString device, name;
            if (DmControl::parseDeviceName(body, device, name)) emit deviceNamed(device, network::DeviceIdentity::cleanName(name));
            return;
        }
        case DmControl::Kind::AccountKeys: {
            QJsonObject json;
            std::optional<network::AccountKeys::Keys> keys;
            if (DmControl::parseAccountKeys(body, json)) keys = network::AccountKeys::fromJson(json);
            bool grew = false;
            const bool stored = keys && network::AccountKeys::import(owner_.session_->dmAccountId(), owner_.session_->dmMasterKey(), *keys, &grew);
            const quint32 version = keys ? keys->version : 0;
            if (keys) keys->wipe();
            if (!stored) qWarning() << "DM: account keys from another device were not taken";

            // Held now (taken, or the preferred pair of that version kept): the sender stops sending them.
            if (stored) send(DmControl::encodeAccountKeysAck(version));
            emit accountKeysReceived(stored, grew);
            return;
        }
        case DmControl::Kind::AccountKeysAck: {
            quint32 version = 0;
            if (DmControl::parseAccountKeysAck(body, version))
                network::AccountKeys::acknowledge(owner_.session_->dmAccountId(), owner_.session_->dmMasterKey(), fromDeviceId, version);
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
            if (DmControl::parseKeysNeed(body, version) && model::ids::isDeviceId(fromDeviceId)) emit keysNeeded(fromDeviceId, version);
            return;
        }
        case DmControl::Kind::KeysNone: {
            quint32 version = 0;
            if (DmControl::parseKeysNone(body, version) && model::ids::isDeviceId(fromDeviceId)) emit keysAbsent(fromDeviceId, version);
            return;
        }
        default:
            // The empty control only starts a session's chains; anything else is not known here.
            if (!DmControl::isEmptyControl(body))
                qWarning() << "DM: dropping an unknown control from another device of this account";
            return;
    }
}

int DmOwnDevices::adoptMessages(const QString& peerUserId, const QList<SyncedMessage>& messages) {
    const QString account = owner_.session_->dmAccountId();
    const QString own = owner_.ownUserId();
    // Someone here, or on a linked server (a found person's, or an address nobody was found at, the other
    // device's conversation is this one's alike).
    if (account.isEmpty() || messages.isEmpty() || !network::peer::isKey(peerUserId) || peerUserId == own) return 0;

    // A conversation another device has and this one not yet: it has it now, keeping history both ways.
    if (!owner_.ensureConversation(peerUserId)) return 0;
    bool readable = true;
    const network::DmConversationState::State state = dmconv::state(account, peerUserId, owner_.session_->dmMasterKey(), &readable);
    if (!readable || !state.keepOutgoing || !state.keepIncoming) return 0;

    QVector<DmHistoryStore::MessageRecord> records;
    try {
        records = DmHistoryStore::load(account, peerUserId, owner_.session_->dmMasterKey());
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
    DmHistoryStore::replaceAll(account, peerUserId, owner_.session_->dmMasterKey(), records);

    // Their files are this device's to fetch, from the server's pinned copies.
    utils::AttachmentImages::instance().setDmAccount(account);
    utils::AttachmentFiles::instance().setDmAccount(account);
    for (const SyncedMessage& m : fresh) {
        for (const auto& image : utils::MessageMarkup::attachments(m.body)) utils::AttachmentImages::instance().collect(image, true);
        for (const auto& file : utils::MessageMarkup::files(m.body)) utils::AttachmentFiles::instance().collect(file, true);
    }

    if (newest) emit owner_.lastMessagePreviewChanged(peerUserId, owner_.previewOf(fresh.last().body), false);
    emit historyMerged(peerUserId);
    return static_cast<int>(fresh.size());
}

std::optional<DmHistoryStore::MessageRecord> DmOwnDevices::stored(const QString& peerUserId, const QString& messageId) const {
    try {
        for (const auto& r : DmHistoryStore::load(owner_.session_->dmAccountId(), peerUserId, owner_.session_->dmMasterKey()))
            if (r.event.isEmpty() && r.id == messageId) return r;
    } catch (const std::exception&) {
    }
    return std::nullopt;
}

bool DmOwnDevices::adoptEdit(const QString& peerUserId, const QString& messageId, const QString& body) {
    const QString account = owner_.session_->dmAccountId();
    if (account.isEmpty() || messageId.isEmpty() || body.isEmpty()) return false;

    const auto r = stored(peerUserId, messageId);
    if (r && r->plaintext == body) return true;
    if (!r || r->fromUserId.isEmpty()
        || !DmHistoryStore::editMessage(account, peerUserId, owner_.session_->dmMasterKey(), r->fromUserId, messageId, body))
        return false;

    if (peerUserId == owner_.session_->currentDmPeerId()) owner_.uiController_->getMessageModel()->editMessage(messageId, body);
    return true;
}

bool DmOwnDevices::adoptRemoval(const QString& peerUserId, const QString& messageId) {
    const QString account = owner_.session_->dmAccountId();
    if (account.isEmpty() || messageId.isEmpty()) return false;

    const auto r = stored(peerUserId, messageId);
    if (!r || r->fromUserId.isEmpty()) return false;

    // The server's copies of its files are the sender's to take back, not this device's.
    owner_.forgetImagesOf(peerUserId, r->fromUserId, messageId, false);
    if (!DmHistoryStore::deleteMessageRecord(account, peerUserId, owner_.session_->dmMasterKey(), r->fromUserId, messageId)) return false;

    if (peerUserId == owner_.session_->currentDmPeerId()) owner_.uiController_->getMessageModel()->deleteMessage(messageId);
    return true;
}

bool DmOwnDevices::adoptPin(const QString& peerUserId, const QString& messageId, qint64 pinnedAtMs, const QString& pinnedBy) {
    const QString account = owner_.session_->dmAccountId();
    if (account.isEmpty() || messageId.isEmpty() || pinnedAtMs < 0) return false;

    bool changed = false;
    try {
        changed = DmHistoryStore::setPinned(account, peerUserId, owner_.session_->dmMasterKey(), messageId, pinnedAtMs,
                                            pinnedAtMs > 0 ? pinnedBy : QString());
    } catch (const std::exception& e) {
        qWarning() << "Sync: a DM pin could not be applied:" << e.what();
        return false;
    }
    if (!changed) return false;

    if (peerUserId == owner_.session_->currentDmPeerId()) {
        const QDateTime at = pinnedAtMs > 0 ? QDateTime::fromMSecsSinceEpoch(pinnedAtMs) : QDateTime();
        owner_.uiController_->getMessageModel()->setPinned(messageId, at, network::peer::numericId(pinnedBy));
    }
    emit owner_.pinsChanged(peerUserId);
    return true;
}

}
