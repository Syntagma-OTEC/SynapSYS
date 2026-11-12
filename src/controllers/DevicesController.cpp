#include "DevicesController.h"

#include <QDebug>
#include <QJsonObject>
#include <QScopeGuard>
#include <sodium.h>

#include <algorithm>

#include "src/controllers/MessageController.h"
#include "src/controllers/dm/DmWire.h"
#include "src/network/AccountKeys.h"
#include "src/network/DeviceIdentity.h"
#include "src/network/DeviceNames.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/utils/DmControl.h"

using synapsys::network::AccountKeys;
using synapsys::network::DeviceIdentity;
using synapsys::network::DeviceList;
using synapsys::network::DeviceNames;

namespace synapsys::controller {

namespace {
    /** @brief Overwrites a secret held in a string, then empties it. */
    void wipeString(QString& secret) {
        if (!secret.isEmpty()) {
            secret.detach();
            sodium_memzero(secret.data(), static_cast<size_t>(secret.size()) * sizeof(QChar));
        }
        secret.clear();
    }

    /**
     * @brief The account-keys control, with as many older SKs as fit an own-device marker (17d-2).
     *
     * The ring lets a device open entries sealed before the keys were last
     * replaced; the newest ones first, the rest stay behind.
     */
    QString keysMarker(const AccountKeys::Keys& keys) {
        AccountKeys::Keys trimmed = keys;
        while (true) {
            const QString marker = utils::DmControl::encodeAccountKeys(AccountKeys::toJson(trimmed, !trimmed.ring.isEmpty()));
            // The copy shares the caller's buffers, which the caller wipes once this one is gone.
            if (marker.size() <= utils::DmControl::kMaxOwnMarker || trimmed.ring.isEmpty()) return marker;
            trimmed.ring.removeLast();
        }
    }
}

DevicesController::DevicesController(session::ClientSession* session, MessageController* messageController,
                                     network::SocketManager* socketManager, QObject* parent)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      socketManager_(socketManager)
{
    Q_ASSERT(session_);
    Q_ASSERT(messageController_);
    Q_ASSERT(socketManager_);
}

void DevicesController::connectSignals() {
    connect(messageController_, &MessageController::deviceFrame, this, &DevicesController::onDeviceFrame);

    // The codes the removal asked for: made, so the list goes; refused, so nothing is removed.
    connect(messageController_, &MessageController::backupCodeRegenerationAccepted, this, [this] {
        if (state_ != State::Removing || publishing_ || removing_.isEmpty()) return;
        wipeString(credential_);
        publishWithout();
    });
    connect(messageController_, &MessageController::backupCodeRegenerationFailed, this, [this](const QString& why) {
        if (state_ != State::Removing || publishing_ || removing_.isEmpty()) return;
        failRemoval(why);
    });

    // A connection that ends takes a removal halfway with it; the next list says where it stood.
    connect(socketManager_, &network::SocketManager::connectionEnded, this, [this] {
        fetching_ = false;
        keysResent_ = false;
        if (state_ == State::Removing) failRemoval(QStringLiteral("DISCONNECTED"));
        else if (state_ == State::Loading) setState(State::Idle);
    });
}

void DevicesController::setOwnControlSender(std::function<bool(const QString&)> sender) {
    ownControlSender_ = std::move(sender);
}

void DevicesController::setMaxDevices(int max) {
    max = std::clamp(max, 1, DeviceList::kMaxDevices);
    if (max == maxDevices_) return;
    maxDevices_ = max;
    emit devicesChanged();
}

bool DevicesController::canLinkMore() const {
    return list_ && list_->ids.size() < maxDevices_;
}

void DevicesController::setState(State state) {
    if (state_ == state) return;
    state_ = state;
    emit stateChanged(state_);
}

void DevicesController::resetPending() {
    list_.reset();
    lastActive_.clear();
    removing_.clear();
    publishing_.reset();
    retriedStale_ = false;
    fetching_ = false;
    wipeString(credential_);
    maxDevices_ = DeviceList::kMaxDevices;
    state_ = State::Idle;
}

QStringList DevicesController::deviceIds() const {
    if (!list_ || session_->dmAccountId().isEmpty()) return {};
    return list_->ids;
}

QList<DevicesController::Device> DevicesController::devices() const {
    QList<Device> out;
    const QString account = session_->dmAccountId();
    if (!list_ || account.isEmpty()) return out;

    const QMap<QString, DeviceNames::Entry> names = DeviceNames::load(account, session_->dmMasterKey());
    const DeviceIdentity::Device own = DeviceIdentity::load(account, session_->dmMasterKey());

    for (const QString& id : list_->ids) {
        Device d;
        d.deviceId = id;
        d.thisDevice = id == session_->dmDeviceId();
        d.lastActiveMs = lastActive_.value(id);
        if (d.thisDevice && own.isValid()) {
            d.name = own.name;
            d.platform = own.platform;
        } else if (const auto it = names.constFind(id); it != names.constEnd()) {
            d.name = it->name;
            d.platform = it->platform;
        }
        out.append(d);
    }

    // This device first, then by name.
    std::stable_sort(out.begin(), out.end(), [](const Device& a, const Device& b) {
        if (a.thisDevice != b.thisDevice) return a.thisDevice;
        return a.name.localeAwareCompare(b.name) < 0;
    });
    return out;
}

void DevicesController::refresh() {
    if (session_->dmAccountId().isEmpty() || !session_->isDmDeviceLinked()) {
        emit failed(QStringLiteral("refresh"), QStringLiteral("NOT_LINKED"));
        return;
    }
    fetching_ = true;
    if (state_ == State::Idle) setState(State::Loading);
    socketManager_->requestDeviceList(QString::number(session_->user().userId()));
}

void DevicesController::onDeviceFrame(quint32 magic, const QJsonObject& obj) {
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    if (account.isEmpty()) return;

    // One's own list changed (a device linked, or removed elsewhere): read again.
    if (magic == MAGIC_DEVICE_LIST_CHANGED) {
        if (obj.value("userId").toString() == own && session_->isDmDeviceLinked() && state_ != State::Removing) refresh();
        return;
    }

    // This device named itself: the list and the last-active times come with the answer.
    if (magic == MAGIC_DEVICE_HELLO_RESPONSE) {
        if (obj.value("state").toString() != QLatin1String("linked")) return;
        const auto list = DeviceList::fromJson(QJsonObject{ {"version", obj.value("listVersion")},
                                                            {"devices", obj.value("devices")},
                                                            {"signature", obj.value("signature")} });
        // Kept through the one store of own lists: an older or conflicting one is not shown.
        if (list && list->verify(session_->dmIdentity().signPublicKey, socketManager_->currentServerIdentityKey(), own)
            && DeviceList::remember(account, own, session_->dmMasterKey(), *list).accepted()) {
            list_ = DeviceList::cached(account, own, session_->dmMasterKey());
            lastActive_ = dmwire::lastActiveOf(obj);
            maxDevices_ = std::clamp(obj.value("maxDevices").toInt(DeviceList::kMaxDevices), 1, DeviceList::kMaxDevices);
            emit devicesChanged();
        }

        // Account keys a removal made that a device has not acknowledged yet: sent again, once a sign-in.
        resendUnackedKeys();
        return;
    }

    if (magic == MAGIC_DEVICE_LIST_FETCH_RESPONSE) {
        if (obj.value("userId").toString() != own) return;
        const bool asked = fetching_;
        fetching_ = false;
        if (state_ == State::Loading) setState(State::Idle);

        if (obj.value("status").toString() != QLatin1String("success")) {
            if (asked) emit failed(QStringLiteral("refresh"), obj.value("error").toString());
            return;
        }

        const auto answer = dmwire::parseListAnswer(obj);
        if (!answer || !dmwire::listAnswerSigned(*answer, socketManager_->currentServerIdentityKey())
            || !answer->list.verify(session_->dmIdentity().signPublicKey, socketManager_->currentServerIdentityKey(), own)) {
            qWarning() << "Devices: the account's list did not verify; not shown";
            if (asked) emit failed(QStringLiteral("refresh"), QStringLiteral("BAD_SIGNATURE"));
            return;
        }

        // Never back to an older version than one already seen, nor to another list of the same one.
        if (!DeviceList::remember(account, own, session_->dmMasterKey(), answer->list).accepted()) {
            qWarning() << "Devices: the server handed out an older list of this account's devices; ignored";
            return;
        }
        list_ = DeviceList::cached(account, own, session_->dmMasterKey());
        if (!list_) return;
        lastActive_ = answer->lastActive;
        DeviceNames::keepOnly(account, session_->dmMasterKey(), list_->ids);
        emit devicesChanged();

        // A removal refused as stale, with the list read again: published once more on top of it.
        if (state_ == State::Removing && !publishing_ && retriedStale_) publishWithout();
        return;
    }

    if (magic == MAGIC_DEVICE_LIST_PUBLISH_RESPONSE) {
        if (state_ != State::Removing || !publishing_) return;

        if (obj.value("status").toString() == QLatin1String("success")) {
            finishRemoval();
            return;
        }

        // Someone else changed the list meanwhile: read it again and try once more.
        const QString error = obj.value("error").toString();
        publishing_.reset();
        if (error == QLatin1String("STALE_VERSION") && !retriedStale_) {
            retriedStale_ = true;
            fetching_ = true;
            socketManager_->requestDeviceList(own);
            return;
        }
        failRemoval(error.isEmpty() ? QStringLiteral("SERVER_ERROR") : error);
    }
}

bool DevicesController::rename(const QString& deviceId, const QString& name) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || !list_ || !list_->contains(deviceId)) {
        emit failed(QStringLiteral("rename"), QStringLiteral("NOT_LISTED"));
        return false;
    }

    const QString cleaned = DeviceIdentity::cleanName(name);
    const bool kept = deviceId == session_->dmDeviceId()
        ? DeviceIdentity::setName(account, session_->dmMasterKey(), cleaned)
        : DeviceNames::set(account, session_->dmMasterKey(), deviceId, cleaned);
    if (!kept) {
        emit failed(QStringLiteral("rename"), QStringLiteral("WRITE_FAILED"));
        return false;
    }

    // The account's other devices hear of it, sealed; the server never does.
    if (ownControlSender_) ownControlSender_(utils::DmControl::encodeDeviceName(deviceId, cleaned));

    emit renamed(deviceId, cleaned);
    emit devicesChanged();
    return true;
}

void DevicesController::onOwnDeviceNamed(const QString& deviceId, const QString& name) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || !dmwire::isDeviceId(deviceId)) return;

    // Renamed on another device: this one's own file too, when it is this one.
    if (deviceId == session_->dmDeviceId()) DeviceIdentity::setName(account, session_->dmMasterKey(), name);
    else DeviceNames::set(account, session_->dmMasterKey(), deviceId, name);
    emit devicesChanged();
}

void DevicesController::noteLinkedDevice(const QString& deviceId, const QString& name, const QString& platform) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty()) return;
    DeviceNames::set(account, session_->dmMasterKey(), deviceId, name, platform);
    refresh();
}

bool DevicesController::remove(const QString& deviceId, const QString& credential) {
    const auto refuse = [this](const QString& why) {
        emit failed(QStringLiteral("remove"), why);
        return false;
    };

    if (state_ == State::Removing) return refuse(QStringLiteral("BUSY"));
    if (!session_->isDmDeviceLinked() || !list_) return refuse(QStringLiteral("NOT_LINKED"));
    if (deviceId == session_->dmDeviceId()) return refuse(QStringLiteral("THIS_DEVICE"));
    if (!list_->contains(deviceId)) return refuse(QStringLiteral("NOT_LISTED"));
    if (credential.isEmpty()) return refuse(QStringLiteral("NO_CREDENTIAL"));

    removing_ = deviceId;
    retriedStale_ = false;
    publishing_.reset();
    credential_ = credential;
    setState(State::Removing);

    // The password first: a wrong one removes nothing. The codes page follows the codes.
    socketManager_->sendBackupCodeRegenerate(credential_);
    return true;
}

void DevicesController::publishWithout() {
    const QString own = QString::number(session_->user().userId());

    // On top of the newest own list this device knows, not merely the one shown.
    if (const auto cached = DeviceList::cached(session_->dmAccountId(), own, session_->dmMasterKey())) list_ = cached;
    if (!list_ || !list_->contains(removing_)) {
        // Gone already (removed elsewhere meanwhile): what is left is the keys.
        if (list_ && !removing_.isEmpty()) {
            publishing_ = list_;
            finishRemoval();
            return;
        }
        failRemoval(QStringLiteral("NOT_LISTED"));
        return;
    }

    DeviceList next;
    next.version = list_->version + 1;
    next.ids = list_->ids;
    next.ids.removeAll(removing_);
    if (!next.sign(session_->dmIdentity().signPrivateKey, socketManager_->currentServerIdentityKey(), own)) {
        failRemoval(QStringLiteral("BAD_SIGNATURE"));
        return;
    }

    publishing_ = next;
    socketManager_->sendDeviceListPublish(next.toJson(), { removing_ });
}

void DevicesController::finishRemoval() {
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    const QString gone = removing_;
    const DeviceList published = *publishing_;

    DeviceList::remember(account, own, session_->dmMasterKey(), published);
    list_ = published;
    DeviceNames::keepOnly(account, session_->dmMasterKey(), published.ids);

    // New account keys, of the list's version: the removed device keeps only the old ones. Sent,
    // sealed, to the devices that remain, and again at each sign-in until each acknowledges them.
    QStringList others = published.ids;
    others.removeAll(session_->dmDeviceId());
    AccountKeys::Keys keys = AccountKeys::replace(account, session_->dmMasterKey(), published.version, others);
    if (keys.isValid()) {
        if (ownControlSender_) ownControlSender_(keysMarker(keys));
    } else {
        qWarning() << "Devices: the account keys could not be replaced after a removal";
    }
    keys.wipe();

    removing_.clear();
    publishing_.reset();
    retriedStale_ = false;
    setState(State::Idle);
    emit removed(gone);
    emit devicesChanged();
}

void DevicesController::resendUnackedKeys() {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || !ownControlSender_ || keysResent_) return;

    AccountKeys::Keys keys = AccountKeys::load(account, session_->dmMasterKey());
    const auto wipeKeys = qScopeGuard([&keys] { keys.wipe(); });
    if (!keys.isValid() || keys.unacked.isEmpty()) return;

    // Only devices still listed are waited for.
    if (list_) {
        QStringList listed;
        for (const QString& id : keys.unacked)
            if (list_->contains(id)) listed << id;
        if (listed != keys.unacked) AccountKeys::setUnacked(account, session_->dmMasterKey(), listed);
        if (listed.isEmpty()) return;
    }

    keysResent_ = true;
    ownControlSender_(keysMarker(keys));
}

void DevicesController::failRemoval(const QString& error) {
    removing_.clear();
    publishing_.reset();
    retriedStale_ = false;
    wipeString(credential_);
    setState(State::Idle);
    emit failed(QStringLiteral("remove"), error);
}

} // namespace synapsys::controller
