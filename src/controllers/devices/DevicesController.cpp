#include "DevicesController.h"
#include "src/crypto/SecretWipe.h"

#include <QDebug>
#include <QJsonObject>
#include <QScopeGuard>
#include <sodium.h>

#include <algorithm>
#include <utility>

#include "src/controllers/chat/MessageController.h"
#include "src/network/wire/DmWire.h"
#include "src/vault/AccountKeys.h"
#include "src/crypto/DeviceIdentity.h"
#include "src/store/DeviceNames.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/network/wire/DmControl.h"

using synapsys::network::AccountKeys;
using synapsys::network::DeviceIdentity;
using synapsys::network::DeviceList;
using synapsys::network::DeviceNames;

namespace synapsys::controller {

namespace {

    /**
     * @brief The account-keys control, with as many older SKs as fit an own-device marker.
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

    // The codes the removal asked for: made, so the new pair is kept and the list goes; refused, so nothing is removed.
    connect(messageController_, &MessageController::backupCodeRegenerationAccepted, this, [this] {
        // Made again after the list went (codesCleared): the removal is through.
        if (!reissueFor_.isEmpty()) {
            endReissue();
            return;
        }
        if (state_ != State::Removing || publishing_ || removing_.isEmpty()) return;

        // Codes made again over the pair held, as the new one could not be kept: the removal stops there.
        if (rewrapping_) {
            rewrapping_ = false;
            failRemoval(QStringLiteral("WRITE_FAILED"));
            return;
        }

        // The server's codes wrap the new pair now. Not kept here: they are made again over the pair
        // this device holds, so no wraps stay on a pair no device has.
        installNext();
        if (next_.isValid() && !nextInstalled_) {
            AccountKeys::Keys held = AccountKeys::load(session_->dmAccountId(), session_->dmMasterKey());
            std::optional<network::CodeWraps::Material> material;
            if (held.isValid() && codeMaterial_) material = codeMaterial_(held);
            held.wipe();
            if (material) {
                rewrapping_ = true;
                socketManager_->account().sendBackupCodeRegenerate(credential_, std::move(material));
                return;
            }
            failRemoval(QStringLiteral("WRITE_FAILED"));
            return;
        }
        publishWithout();
    });
    connect(messageController_, &MessageController::backupCodeRegenerationRefused, this, [this](const QString& code, const QString& why) {
        if (!reissueFor_.isEmpty()) {
            qWarning() << "Devices: the codes a removed device had replaced could not be made again:" << code;
            endReissue();
            return;
        }
        if (state_ != State::Removing || publishing_ || removing_.isEmpty()) return;
        rewrapping_ = false;

        // A wrong password by its code (the pop-ups say it in their words, and making room asks again);
        // anything else as the server said it.
        failRemoval(code == QLatin1String("WRONG_PASSWORD") ? code : why);
    });

    // A connection that ends takes a removal halfway with it; the next list says where it stood.
    connect(socketManager_, &network::SocketManager::connectionEnded, this, [this] {
        fetching_ = false;
        keysResent_ = false;
        keysAnswered_.clear();
        if (!reissueFor_.isEmpty()) endReissue();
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
    retriedStale_ = catchingUp_ = false;
    fetching_ = false;
    synapsys::crypto::wipeOwned(credential_);
    next_.wipe();
    next_ = AccountKeys::Keys{};
    nextInstalled_ = false;
    roomMade_ = rewrapping_ = false;
    reissueFor_.clear();
    keysAnswered_.clear();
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

void DevicesController::onDeviceFrame(Magic magic, const QJsonObject& obj) {
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    if (account.isEmpty()) return;

    // One's own list changed (a device linked, or removed elsewhere): read again.
    if (magic == Magic::DeviceListChanged) {
        if (obj.value("userId").toString() == own && session_->isDmDeviceLinked() && state_ != State::Removing) refresh();
        return;
    }

    // This device named itself: the list and the last-active times come with the answer.
    if (magic == Magic::DeviceHelloResponse) {
        if (obj.value("state").toString() != QLatin1String("linked")) return;
        const auto list = DeviceList::fromJson(QJsonObject{ {"version", obj.value("listVersion")},
                                                            {"devices", obj.value("devices")},
                                                            {"signature", obj.value("signature")} });
        // Kept through the one store of own lists: an older or conflicting one is not shown.
        // Signed by the account's key and proven in the server's key log.
        if (list && list->verify(session_->dmIdentity().signPublicKey, socketManager_->currentServerIdentityKey(), own)
            && dmwire::helloListLogged(obj, session_->user().userId(), *list, socketManager_->currentServerIdentityKey())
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

    if (magic == Magic::DeviceListFetchResponse) {
        if (obj.value("userId").toString() != own) return;

        // Asked for by a recovery on this device, not linked yet: not this device's identity's list yet.
        if (!fetching_ && !session_->isDmDeviceLinked()) return;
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

    if (magic == Magic::DeviceListPublishResponse) {
        if (state_ != State::Removing || !publishing_) return;

        // The list caught up with the keys: the removal itself starts on top of it.
        if (catchingUp_) {
            catchingUp_ = false;
            if (obj.value("status").toString() != QLatin1String("success")) return failRemoval(obj.value("error").toString(QStringLiteral("SERVER_ERROR")));
            DeviceList::remember(account, own, session_->dmMasterKey(), *publishing_);
            list_ = *publishing_;
            publishing_.reset();
            const QString device = std::exchange(removing_, QString());
            QString credential = std::exchange(credential_, QString());
            state_ = State::Idle;
            remove(device, credential);
            synapsys::crypto::wipeOwned(credential);
            return;
        }

        if (obj.value("status").toString() == QLatin1String("success")) {
            finishRemoval(obj.value("codesCleared").toBool());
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
    if (account.isEmpty() || !model::ids::isDeviceId(deviceId)) return;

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

    // The pair that replaces the account's, made now: the new codes wrap its code key.
    AccountKeys::Keys held = AccountKeys::load(session_->dmAccountId(), session_->dmMasterKey());
    const auto wipeHeld = qScopeGuard([&held] { held.wipe(); });
    // Keys a failed removal kept are ahead of the list, which refuses their successor: the list catches up first, unchanged.
    if (held.isValid() && held.version > list_->version) {
        DeviceList same = *list_;
        same.version = list_->version + 1;
        if (!same.sign(session_->dmIdentity().signPrivateKey, socketManager_->currentServerIdentityKey(), QString::number(session_->user().userId())))
            return refuse(QStringLiteral("BAD_SIGNATURE"));
        removing_ = deviceId;
        credential_ = credential;
        catchingUp_ = true;
        publishing_ = same;
        setState(State::Removing);
        socketManager_->sendDeviceListPublish(same.toJson());
        return true;
    }

    next_.wipe();
    next_ = AccountKeys::successor(held, list_->version + 1);
    nextInstalled_ = false;
    std::optional<network::CodeWraps::Material> material;
    if (next_.isValid() && codeMaterial_) material = codeMaterial_(next_);
    if (!material) qWarning() << "Devices: the removal's new codes go without wraps of the new code key";

    // The password first: a wrong one removes nothing. The codes page follows the codes.
    return beginRemoval(deviceId, false, credential, std::move(material));
}

bool DevicesController::completeRemoval(const QString& deviceId, const QString& credential) {
    const auto refuse = [this](const QString& why) {
        emit failed(QStringLiteral("remove"), why);
        return false;
    };

    if (state_ == State::Removing || !reissueFor_.isEmpty()) return refuse(QStringLiteral("BUSY"));
    if (!session_->isDmDeviceLinked() || !list_) return refuse(QStringLiteral("NOT_LINKED"));
    if (deviceId == session_->dmDeviceId() || !model::ids::isDeviceId(deviceId)) return refuse(QStringLiteral("THIS_DEVICE"));
    if (list_->contains(deviceId)) return refuse(QStringLiteral("NOT_ALLOWED"));
    if (credential.isEmpty()) return refuse(QStringLiteral("NO_CREDENTIAL"));

    // Off the list already (the recovery's own list took it off): the new pair is of that list's version.
    AccountKeys::Keys held = AccountKeys::load(session_->dmAccountId(), session_->dmMasterKey());
    const auto wipeHeld = qScopeGuard([&held] { held.wipe(); });
    next_.wipe();
    next_ = AccountKeys::successor(held, list_->version);
    nextInstalled_ = false;
    std::optional<network::CodeWraps::Material> material;
    if (next_.isValid() && codeMaterial_) material = codeMaterial_(next_);
    if (!material) {
        next_.wipe();
        next_ = AccountKeys::Keys{};
        return refuse(QStringLiteral("WRITE_FAILED"));
    }

    // As a removal from here on: the codes with the new pair's wraps, the pair kept, then sent to the others.
    return beginRemoval(deviceId, true, credential, std::move(material));
}

bool DevicesController::beginRemoval(const QString& deviceId, bool roomMade, const QString& credential,
                                     std::optional<network::CodeWraps::Material> material) {
    removing_ = deviceId;
    roomMade_ = roomMade;
    rewrapping_ = false;
    retriedStale_ = false;
    publishing_.reset();
    credential_ = credential;
    setState(State::Removing);
    socketManager_->account().sendBackupCodeRegenerate(credential_, std::move(material));
    return true;
}

void DevicesController::installNext() {
    if (!next_.isValid() || nextInstalled_) return;

    // Kept before the list goes: the codes on the server wrap this pair's code key from now on.
    // It reaches the devices that remain once the list is taken (finishRemoval()).
    QStringList others = list_ ? list_->ids : QStringList();
    others.removeAll(session_->dmDeviceId());
    others.removeAll(removing_);
    next_.unacked = others;
    nextInstalled_ = AccountKeys::install(session_->dmAccountId(), session_->dmMasterKey(), next_);
    if (!nextInstalled_) qWarning() << "Devices: the removal's new account keys could not be kept";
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

void DevicesController::finishRemoval(bool codesCleared) {
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    const QString gone = removing_;
    const DeviceList published = *publishing_;

    DeviceList::remember(account, own, session_->dmMasterKey(), published);
    list_ = published;
    DeviceNames::keepOnly(account, session_->dmMasterKey(), published.ids);

    // New account keys, made before the codes: the removed device keeps only the old ones. Sent,
    // sealed, to the devices that remain, and again at each sign-in until each acknowledges them.
    // Made here only when they could not be kept before.
    QStringList others = published.ids;
    others.removeAll(session_->dmDeviceId());
    AccountKeys::Keys keys;
    if (nextInstalled_) {
        AccountKeys::setUnacked(account, session_->dmMasterKey(), others);
        keys = AccountKeys::load(account, session_->dmMasterKey());
    } else {
        keys = AccountKeys::replace(account, session_->dmMasterKey(), published.version, others);
    }
    next_.wipe();
    next_ = AccountKeys::Keys{};
    nextInstalled_ = false;
    if (keys.isValid()) {
        if (ownControlSender_) ownControlSender_(keysMarker(keys));
    } else {
        qWarning() << "Devices: the account keys could not be replaced after a removal";
    }
    keys.wipe();

    removing_.clear();
    publishing_.reset();
    retriedStale_ = false;

    // The codes on file were the removed device's own (it made a set meanwhile), and went with it: made
    // again with the removal's password, over the new pair; the codes page shows those.
    if (codesCleared && !credential_.isEmpty()) {
        qInfo() << "Devices: the removed device had made the codes on file; making them again";
        reissueFor_ = gone;
        socketManager_->account().sendBackupCodeRegenerate(credential_);
    } else {
        synapsys::crypto::wipeOwned(credential_);
        roomMade_ = false;
    }
    setState(State::Idle);
    emit removed(gone);
    emit devicesChanged();
}

void DevicesController::endReissue() {
    reissueFor_.clear();
    roomMade_ = false;
    synapsys::crypto::wipeOwned(credential_);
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

bool DevicesController::answerKeysNeed(const QString& deviceId, quint32 version) {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || !ownControlSender_ || !list_ || !list_->contains(deviceId)
        || deviceId == session_->dmDeviceId() || keysAnswered_.contains(version))
        return false;

    AccountKeys::Keys keys = AccountKeys::load(account, session_->dmMasterKey());
    const auto wipeKeys = qScopeGuard([&keys] { keys.wipe(); });
    if (!keys.isValid()) return false;

    // Not held here either, though this device is past that version: a gap in the ring, which the
    // asker may then fold over after a week. A version this device has yet to get: no answer.
    if (keys.sksFor(version).isEmpty()) {
        if (keys.version >= version) {
            keysAnswered_.insert(version);
            ownControlSender_(utils::DmControl::encodeKeysNone(version));
            qInfo() << "Devices: another device asked for the sync key of version" << version << "; none is held here either";
        }
        return false;
    }

    // The asked-for SKs first in the ring, so they survive the marker's trim; the rest after them.
    if (version != keys.version) {
        QList<AccountKeys::OldSk> wanted, rest;
        for (const AccountKeys::OldSk& old : keys.ring) (old.version == version ? wanted : rest).append(old);
        keys.ring = wanted + rest;
    }
    keysAnswered_.insert(version);
    ownControlSender_(keysMarker(keys));
    qInfo() << "Devices: sent the account keys to a device that lacked the sync key of version" << version;
    return true;
}

void DevicesController::failRemoval(const QString& error) {
    // The new pair was kept already (the codes wrap it): every listed device gets it, a key change without a removal.
    if (nextInstalled_ && ownControlSender_) {
        const QString account = session_->dmAccountId();
        QStringList others = list_ ? list_->ids : QStringList();
        others.removeAll(session_->dmDeviceId());
        AccountKeys::setUnacked(account, session_->dmMasterKey(), others);
        AccountKeys::Keys keys = AccountKeys::load(account, session_->dmMasterKey());
        if (keys.isValid() && !others.isEmpty()) ownControlSender_(keysMarker(keys));
        keys.wipe();
    }
    next_.wipe();
    next_ = AccountKeys::Keys{};
    nextInstalled_ = false;

    removing_.clear();
    publishing_.reset();
    retriedStale_ = catchingUp_ = false;
    rewrapping_ = false;
    roomMade_ = false;
    synapsys::crypto::wipeOwned(credential_);
    setState(State::Idle);
    emit failed(QStringLiteral("remove"), error);
}

} // namespace synapsys::controller
