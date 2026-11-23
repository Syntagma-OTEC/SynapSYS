#include "LinkController.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <sodium.h>

#include "src/controllers/chat/MessageController.h"
#include "src/network/wire/DmWire.h"
#include "src/crypto/DeviceIdentity.h"
#include "src/crypto/DeviceList.h"
#include "src/store/DeviceNames.h"
#include "src/vault/LocalVault.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/network/wire/DmControl.h"
#include "src/crypto/LinkWords.h"

using synapsys::crypto::CPace;
using synapsys::crypto::LinkWords;
using synapsys::network::DeviceIdentity;
using synapsys::network::DeviceList;
using synapsys::network::DeviceNames;
using synapsys::network::LinkTransfer;
using synapsys::network::LocalVault;

namespace synapsys::controller {

namespace {
    /**
     * @brief Overwrites key material where it is, then empties it.
     *
     * In place, not after a detach: a detach would zero a fresh copy and
     * leave the bytes in the buffer it shared. Every secret here is a buffer
     * of its own (made by CPace, LinkWords, or copied deep).
     */
    void wipeBytes(QByteArray& bytes) {
        if (!bytes.isEmpty()) sodium_memzero(const_cast<char*>(bytes.constData()), static_cast<size_t>(bytes.size()));
        bytes.clear();
    }

    /** @brief A short reason the server passes on as it is, or the client's own word for it. */
    QString reasonOf(const QString& reason) {
        if (reason == QLatin1String("MISMATCH")) return QStringLiteral("WORDS_MISMATCH");
        return reason.isEmpty() ? QStringLiteral("ENDED") : reason;
    }
}

LinkController::LinkController(session::ClientSession* session, MessageController* messageController,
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

LinkController::~LinkController() {
    clearLink();
}

void LinkController::connectSignals() {
    connect(messageController_, &MessageController::linkFrame, this, &LinkController::onLinkFrame);

    // The list with the new device on it: published (old device), or seen (new device).
    connect(messageController_, &MessageController::deviceFrame, this, [this](quint32 magic, const QJsonObject& obj) {
        const QString own = QString::number(session_->user().userId());

        if (magic == MAGIC_DEVICE_LIST_PUBLISH_RESPONSE && role_ == Role::OldDevice && publishing_) {
            publishing_ = false;
            if (obj.value("status").toString() != QLatin1String("success")) {
                const QString error = obj.value("error").toString();
                published_.reset();
                fail(error == QLatin1String("TOO_MANY_DEVICES") ? error : QStringLiteral("PUBLISH_FAILED"), 0, true);
                return;
            }

            // On the list: the server ends the link (LINKED); this side is done. The list it published
            // is the newest this device knows of its own.
            if (published_) DeviceList::remember(session_->dmAccountId(), own, session_->dmMasterKey(), *published_);
            published_.reset();
            const QString name = newName_;
            const QString id = peerDeviceId_;
            const QString platform = peerPlatform_;
            DeviceNames::set(session_->dmAccountId(), session_->dmMasterKey(), id, name, platform);
            if (ownControlSender_) ownControlSender_(utils::DmControl::encodeDeviceName(id, name));
            clearLink();
            setState(State::Done);
            emit linked(id, name, platform);
            return;
        }

        // The new device: told its account's list changed, with it on, perhaps before the link's end.
        if (magic == MAGIC_DEVICE_LIST_CHANGED && role_ == Role::NewDevice && state_ == State::Finishing
            && obj.value("userId").toString() == own)
            takeUpLink();
    });

    connect(socketManager_, &network::SocketManager::connectionEnded, this, [this] {
        if (role_ == Role::None || state_ == State::Done || state_ == State::Idle || state_ == State::Failed) return;

        // A new device whose stores are in waits for the next connection to say whether it is linked.
        if (role_ == Role::NewDevice && state_ == State::Finishing) return;
        clearLink();
        error_ = QStringLiteral("DISCONNECTED");
        retryAfter_ = 0;
        setState(State::Failed);
        emit failed(error_, 0);
    });
}

void LinkController::setReloadHook(std::function<bool()> reload) {
    reloadHook_ = std::move(reload);
}

void LinkController::setIdentityCheck(std::function<bool()> check) {
    identityCheck_ = std::move(check);
}

void LinkController::setGateHooks(std::function<QJsonObject()> source, std::function<bool(const QJsonObject&)> sink) {
    gateSource_ = std::move(source);
    gateSink_ = std::move(sink);
}

void LinkController::setOwnControlSender(std::function<bool(const QString&)> sender) {
    ownControlSender_ = std::move(sender);
}

void LinkController::setState(State state) {
    if (state_ == state) return;
    state_ = state;
    emit stateChanged(state_);
}

void LinkController::clearLink() {
    wipeBytes(secret_);
    wipeBytes(isk_);
    wipeBytes(macKey_);
    cpace_.reset();
    writer_.reset();
    reader_.reset();
    if (readerKey_) wipeBytes(*readerKey_);
    readerKey_.reset();
    tagSent_ = false;
    peerTagOk_ = false;
    streaming_ = false;
    inFlight_ = 0;
    publishing_ = false;
}

void LinkController::resetPending() {
    clearLink();
    role_ = Role::None;
    state_ = State::Idle;
    words_.clear();
    sid_.clear();
    peerPlatform_.clear();
    peerDeviceId_.clear();
    newName_.clear();
    error_.clear();
    retryAfter_ = 0;
    done_ = total_ = 0;
    reloaded_ = false;
}

// --- Starting ---

bool LinkController::startNewDevice() {
    if (session_->dmAccountId().isEmpty() || session_->dmMasterKey().isEmpty() || session_->isDmDeviceLinked()) {
        error_ = QStringLiteral("NOT_UNLINKED");
        return false;
    }

    clearLink();
    role_ = Role::NewDevice;
    error_.clear();
    retryAfter_ = 0;
    done_ = total_ = 0;
    reloaded_ = false;
    peerDeviceId_.clear();
    peerPlatform_.clear();

    // Six fresh words and a fresh sid: the old ones were good for one try.
    words_ = LinkWords::generate();
    secret_ = LinkWords::secret(words_);
    sid_ = DeviceIdentity::randomHexId();

    socketManager_->sendLinkWait(sid_, DeviceIdentity::currentPlatform());
    setState(State::Waiting);
    emit wordsChanged(words_);
    return true;
}

bool LinkController::startOldDevice(const QStringList& typed) {
    if (role_ != Role::None && state_ != State::Done && state_ != State::Failed && state_ != State::Idle) {
        error_ = QStringLiteral("BUSY");
        return false;
    }
    if (!session_->isDmDeviceLinked() || session_->dmAccountId().isEmpty()) {
        error_ = QStringLiteral("NOT_LINKED");
        return false;
    }
    if (!LinkWords::isValid(typed)) {
        error_ = QStringLiteral("INVALID_WORDS");
        return false;
    }

    clearLink();
    role_ = Role::OldDevice;
    error_.clear();
    retryAfter_ = 0;
    done_ = total_ = 0;
    words_.clear();
    newName_.clear();
    secret_ = LinkWords::secret(typed);

    socketManager_->sendLinkJoin();
    setState(State::Joining);
    return true;
}

// --- Frames ---

void LinkController::onLinkFrame(quint32 magic, const QJsonObject& obj) {
    if (role_ == Role::None) return;
    const bool ok = obj.value("status").toString() != QLatin1String("error") && !obj.contains("error");

    if (magic == MAGIC_LINK_WAIT_RESPONSE) {
        if (role_ == Role::NewDevice && state_ == State::Waiting && !ok)
            fail(obj.value("error").toString(), 0, false);
        return;
    }

    if (magic == MAGIC_LINK_JOIN_RESPONSE) {
        if (role_ != Role::OldDevice || state_ != State::Joining || ok) return;
        const QString error = obj.value("error").toString();
        fail(error.isEmpty() ? QStringLiteral("NO_PENDING_LINK") : error,
             error == QLatin1String("RATE_LIMITED") ? std::max(1, obj.value("retryAfterSeconds").toInt()) : 0, false);
        return;
    }

    if (magic == MAGIC_LINK_PAIRED) {
        const QString role = obj.value("role").toString();
        const bool asNew = role == QLatin1String("new");
        if ((asNew && (role_ != Role::NewDevice || state_ != State::Waiting))
            || (!asNew && (role_ != Role::OldDevice || state_ != State::Joining)))
            return;

        const QString sid = obj.value("sid").toString();
        if (asNew && sid != sid_) {
            fail(QStringLiteral("INVALID_FORMAT"), 0, true, QStringLiteral("INVALID_FORMAT"));
            return;
        }
        sid_ = sid;
        peerDeviceId_ = obj.value("peerDeviceId").toString();
        const QString platform = obj.value("platform").toString();
        // The old device learns the new one's platform; the new one is told nothing of the old one's.
        peerPlatform_ = asNew ? QString() : (DeviceIdentity::isPlatform(platform) ? platform : QStringLiteral("other"));
        if (!model::ids::isDeviceId(sid_) || !model::ids::isDeviceId(peerDeviceId_)) {
            fail(QStringLiteral("INVALID_FORMAT"), 0, true, QStringLiteral("INVALID_FORMAT"));
            return;
        }

        // Both send a share at once; the words are in it, and in nothing else.
        cpace_ = std::make_unique<CPace>();
        const QByteArray share = cpace_->start(secret_, sid_.toLatin1(), asNew ? CPace::Role::NewDevice : CPace::Role::OldDevice);
        wipeBytes(secret_);
        if (share.isEmpty()) {
            fail(QStringLiteral("WORDS_MISMATCH"), 0, true, QStringLiteral("MISMATCH"));
            return;
        }
        setState(State::Exchanging);
        sendHandshake({ {"t", "share"}, {"y", QString::fromLatin1(share.toBase64())} });
        return;
    }

    if (magic == MAGIC_LINK_MSG) {
        // The server's own answer to a payload of this side: over the transfer budget.
        if (!ok) {
            if (obj.value("error").toString() == QLatin1String("RATE_LIMITED"))
                fail(QStringLiteral("RATE_LIMITED"), std::max(1, obj.value("retryAfterSeconds").toInt()), true,
                     QStringLiteral("RATE_LIMITED"));
            return;
        }

        if (obj.contains("ack")) {
            inFlight_ = std::max(0, inFlight_ - std::max(0, obj.value("ack").toInt()));
            pump();
        }

        const QString text = obj.value("payload").toString();
        if (text.isEmpty()) return;
        const auto payload = QByteArray::fromBase64Encoding(text.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);

        // Every payload acknowledged at once: the server holds at most 8 unacknowledged each way.
        socketManager_->sendLinkMessage(QByteArray(), 1);
        if (!payload || (*payload).isEmpty()) {
            fail(QStringLiteral("INVALID_FORMAT"), 0, true, QStringLiteral("INVALID_FORMAT"));
            return;
        }
        onPayload(*payload);
        return;
    }

    if (magic == MAGIC_LINK_END) {
        const QString reason = obj.value("reason").toString();

        // The success the old device's list brings: the end of the link, as planned.
        if (reason == QLatin1String("LINKED")) {
            if (role_ == Role::NewDevice && (state_ == State::Finishing || state_ == State::Transferring)) {
                if (state_ == State::Transferring) {
                    fail(QStringLiteral("TRANSFER_FAILED"), 0, false);
                    return;
                }
                takeUpLink();
            }
            return;
        }
        if (state_ == State::Done || state_ == State::Idle || state_ == State::Failed) return;
        fail(reasonOf(reason), 0, false);
    }
}

void LinkController::sendHandshake(const QJsonObject& msg) {
    ++inFlight_;
    socketManager_->sendLinkMessage(QJsonDocument(msg).toJson(QJsonDocument::Compact));
}

void LinkController::onPayload(const QByteArray& payload) {
    // After "go", the new device reads the transfer.
    if (role_ == Role::NewDevice && streaming_) {
        if (!reader_) return;
        const LinkTransfer::Reader::Status status = reader_->consume(payload);
        done_ = reader_->bytesDone();
        total_ = reader_->bytesTotal();
        if (status == LinkTransfer::Reader::Status::Failed) {
            qWarning() << "Link: the transfer did not read:" << reader_->error();
            fail(QStringLiteral("TRANSFER_FAILED"), 0, true, QStringLiteral("TRANSFER_FAILED"));
            return;
        }
        if (status == LinkTransfer::Reader::Status::Finished) {
            // In, every item written: said so, authenticated, and only then does the old device
            // put this one on the list. Not for an identity that did not sign the list it came with:
            // a device on the list without the account's key could never be used.
            reader_.reset();
            if (identityCheck_ && !identityCheck_()) {
                fail(QStringLiteral("TRANSFER_FAILED"), 0, true, QStringLiteral("TRANSFER_FAILED"));
                return;
            }

            const QByteArray done = LinkTransfer::doneTag(macKey_, sid_, session_->dmDeviceId());
            wipeBytes(macKey_);
            sendHandshake({ {"t", "done"}, {"m", QString::fromLatin1(done.toBase64())} });
            setState(State::Finishing);
        }
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(payload);
    if (!doc.isObject() || payload.size() > 4096) {
        fail(QStringLiteral("INVALID_FORMAT"), 0, true, QStringLiteral("INVALID_FORMAT"));
        return;
    }
    onHandshake(doc.object());
}

void LinkController::onHandshake(const QJsonObject& msg) {
    const QString t = msg.value("t").toString();
    const CPace::Role ownRole = role_ == Role::NewDevice ? CPace::Role::NewDevice : CPace::Role::OldDevice;
    const CPace::Role peerRole = role_ == Role::NewDevice ? CPace::Role::OldDevice : CPace::Role::NewDevice;

    if (t == QLatin1String("share") && state_ == State::Exchanging && cpace_ && isk_.isEmpty()) {
        const QByteArray share = dmwire::bytesOf(msg.value("y"));
        isk_ = share.size() == CPace::kBytes ? cpace_->finish(share) : QByteArray();
        cpace_.reset();
        if (isk_.isEmpty()) {
            fail(QStringLiteral("WORDS_MISMATCH"), 0, true, QStringLiteral("MISMATCH"));
            return;
        }
        macKey_ = LinkTransfer::macKey(isk_);
        tagSent_ = true;

        // The new device says which device it is, under the link's key: the old one puts exactly
        // that one on the list, and keeps the platform it says.
        QJsonObject tag{ {"t", "tag"}, {"c", QString::fromLatin1(CPace::confirmTag(isk_, ownRole).toBase64())} };
        if (role_ == Role::NewDevice) {
            const QString id = session_->dmDeviceId();
            const QString platform = DeviceIdentity::currentPlatform();
            tag["d"] = id;
            tag["p"] = platform;
            tag["m"] = QString::fromLatin1(LinkTransfer::deviceTag(macKey_, sid_, id, platform).toBase64());
        }
        sendHandshake(tag);
        return;
    }

    if (t == QLatin1String("tag") && state_ == State::Exchanging && !isk_.isEmpty() && tagSent_) {
        if (!CPace::checkTag(isk_, peerRole, dmwire::bytesOf(msg.value("c")))) {
            fail(QStringLiteral("WORDS_MISMATCH"), 0, true, QStringLiteral("MISMATCH"));
            return;
        }

        // The old device: the new one's id as it says it, under the link's key, has to be the one
        // the server paired; its platform is taken from it, not from the server.
        if (role_ == Role::OldDevice) {
            const QString id = msg.value("d").toString();
            const QString platform = msg.value("p").toString();
            const QByteArray expected = LinkTransfer::deviceTag(macKey_, sid_, id, platform);
            const QByteArray given = dmwire::bytesOf(msg.value("m"));
            if (id != peerDeviceId_ || !DeviceIdentity::isPlatform(platform) || expected.isEmpty()
                || given.size() != expected.size()
                || sodium_memcmp(given.constData(), expected.constData(), static_cast<size_t>(expected.size())) != 0) {
                fail(QStringLiteral("INVALID_FORMAT"), 0, true, QStringLiteral("INVALID_FORMAT"));
                return;
            }
            peerPlatform_ = platform;
        }
        peerTagOk_ = true;

        // The words matched. The old device asks for a name; the new one waits for it.
        if (role_ == Role::OldDevice) {
            setState(State::Confirm);
            emit confirmRequested(peerPlatform_);
        } else {
            setState(State::ConfirmOnOther);
        }
        return;
    }

    if (t == QLatin1String("go") && role_ == Role::NewDevice && state_ == State::ConfirmOnOther && peerTagOk_) {
        const QString account = session_->dmAccountId();
        const QByteArray key = session_->dmMasterKey();
        const QString ownId = session_->dmDeviceId();
        LinkTransfer::Header expected{ account, QString::number(session_->user().userId()),
                                       LocalVault::serverTag(socketManager_->currentServerIdentityKey()), ownId,
                                       QString() };

        // Every item sealed under this device's own key as it comes; the names kept where they belong.
        auto sink = [account, key, ownId, gateSink = gateSink_](const LinkTransfer::Item& item) -> bool {
            // Who wrote to the sync log: for its first read, which starts once this device is linked.
            if (item.kind == LinkTransfer::Kind::Gate) return !gateSink || gateSink(item.json);
            if (item.kind != LinkTransfer::Kind::Devices)
                return LinkTransfer::writeStore(account, item.name, item.json, key);

            // The names with the platforms, so the other devices show what they run on.
            QMap<QString, DeviceNames::Entry> names;
            const QJsonObject given = item.json.value("names").toObject();
            const QJsonObject platforms = item.json.value("platforms").toObject();
            for (auto it = given.constBegin(); it != given.constEnd(); ++it) {
                if (!model::ids::isDeviceId(it.key())) continue;
                const QString platform = platforms.value(it.key()).toString();
                if (it.key() == ownId) DeviceIdentity::setName(account, key, it.value().toString());
                else names.insert(it.key(), { DeviceIdentity::cleanName(it.value().toString()),
                                              DeviceIdentity::isPlatform(platform) ? platform : QString() });
            }
            return DeviceNames::store(account, key, names);
        };
        auto progress = [this](qint64 done, qint64 total) {
            done_ = done;
            total_ = total;
            emit progressChanged(done, total);
        };

        reader_ = std::make_unique<LinkTransfer::Reader>(isk_, expected, sink, progress);
        wipeBytes(isk_);
        streaming_ = true;
        setState(State::Transferring);
        return;
    }

    // The new device took everything: its word, under the link's key, and only after the whole
    // transfer went out.
    if (t == QLatin1String("done") && role_ == Role::OldDevice && state_ == State::Transferring && writer_
        && writer_->finished()) {
        const QByteArray expected = LinkTransfer::doneTag(macKey_, sid_, peerDeviceId_);
        const QByteArray given = dmwire::bytesOf(msg.value("m"));
        if (expected.isEmpty() || given.size() != expected.size()
            || sodium_memcmp(given.constData(), expected.constData(), static_cast<size_t>(expected.size())) != 0) {
            fail(QStringLiteral("TRANSFER_FAILED"), 0, true, QStringLiteral("TRANSFER_FAILED"));
            return;
        }
        writer_.reset();
        if (readerKey_) wipeBytes(*readerKey_);
        readerKey_.reset();
        wipeBytes(macKey_);
        publishList();
        return;
    }

    fail(QStringLiteral("INVALID_FORMAT"), 0, true, QStringLiteral("INVALID_FORMAT"));
}

// --- The old device's side ---

bool LinkController::accept(const QString& name) {
    if (role_ != Role::OldDevice || state_ != State::Confirm || isk_.isEmpty()) return false;

    newName_ = DeviceIdentity::cleanName(name);
    const QString account = session_->dmAccountId();

    // The names of the account's devices go last: this one's, the others', and the new one's.
    QMap<QString, QString> names;
    QMap<QString, QString> platforms;
    const QMap<QString, DeviceNames::Entry> known = DeviceNames::load(account, session_->dmMasterKey());
    for (auto it = known.constBegin(); it != known.constEnd(); ++it) {
        names.insert(it.key(), it->name);
        platforms.insert(it.key(), it->platform);
    }
    DeviceIdentity::Device own = DeviceIdentity::load(account, session_->dmMasterKey());
    own.wipeSecret();
    if (!own.deviceId.isEmpty()) {
        names.insert(own.deviceId, own.name);
        platforms.insert(own.deviceId, own.platform);
    }
    names.insert(peerDeviceId_, newName_);
    platforms.insert(peerDeviceId_, peerPlatform_);
    while (names.size() > LinkTransfer::kMaxDeviceNames) {
        auto drop = names.begin();
        if (drop.key() == peerDeviceId_ || drop.key() == own.deviceId) ++drop;
        if (drop == names.end()) break;
        names.erase(drop);
    }

    LinkTransfer::Header header{ account, QString::number(session_->user().userId()),
                                 LocalVault::serverTag(socketManager_->currentServerIdentityKey()), peerDeviceId_,
                                 peerPlatform_ };
    readerKey_ = std::make_shared<QByteArray>(session_->dmMasterKey().constData(), session_->dmMasterKey().size());
    const std::shared_ptr<QByteArray> key = readerKey_;
    auto readStore = [account, key](const QString& file) { return LinkTransfer::readStore(account, file, *key); };
    auto progress = [this](qint64 done, qint64 total) {
        done_ = done;
        total_ = total;
        emit progressChanged(done, total);
    };

    writer_ = std::make_unique<LinkTransfer::Writer>(isk_, header, LinkTransfer::exportableFiles(account), readStore, names, progress);
    writer_->setDevicePlatforms(platforms);
    if (gateSource_) writer_->setGate(gateSource_());
    wipeBytes(isk_);

    sendHandshake({ {"t", "go"} });
    setState(State::Transferring);
    pump();
    return true;
}

void LinkController::deny() {
    if (role_ != Role::OldDevice || state_ != State::Confirm) return;
    fail(QStringLiteral("DENIED"), 0, true, QStringLiteral("DENIED"));
}

void LinkController::cancel() {
    if (role_ == Role::None || state_ == State::Idle) return;
    const bool live = state_ != State::Done && state_ != State::Failed;
    if (live) socketManager_->sendLinkEnd(QStringLiteral("CANCELLED"));
    clearLink();
    role_ = Role::None;
    words_.clear();
    setState(State::Idle);
}

void LinkController::pump() {
    if (role_ != Role::OldDevice || state_ != State::Transferring || !writer_) return;

    while (inFlight_ < kWindow && !writer_->finished() && !writer_->failed()) {
        const QByteArray payload = writer_->next();
        if (payload.isEmpty()) break;
        ++inFlight_;
        socketManager_->sendLinkMessage(payload);
    }

    if (writer_->failed()) {
        qWarning() << "Link: the transfer could not be made:" << writer_->error();
        fail(QStringLiteral("TRANSFER_FAILED"), 0, true, QStringLiteral("TRANSFER_FAILED"));
        return;
    }

    // All of it sent: the new device's "done" puts it on the list (onHandshake()), not the
    // acknowledgements, which say only that the server passed the payloads on.
}

void LinkController::publishList() {
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    const auto list = DeviceList::cached(account, own, session_->dmMasterKey());
    if (!list) {
        fail(QStringLiteral("PUBLISH_FAILED"), 0, true, QStringLiteral("ENDED"));
        return;
    }

    DeviceList next;
    next.version = list->version + 1;
    next.ids = list->ids;
    if (!next.ids.contains(peerDeviceId_)) next.ids.append(peerDeviceId_);
    if (next.ids.size() > DeviceList::kMaxDevices
        || !next.sign(session_->dmIdentity().signPrivateKey, socketManager_->currentServerIdentityKey(), own)) {
        fail(QStringLiteral("TOO_MANY_DEVICES"), 0, true, QStringLiteral("ENDED"));
        return;
    }

    setState(State::Finishing);
    publishing_ = true;
    published_ = next;
    socketManager_->sendDeviceListPublish(next.toJson());
}

// --- The new device's side ---

void LinkController::takeUpLink() {
    if (role_ != Role::NewDevice || state_ != State::Finishing || reloaded_) return;
    reloaded_ = true;

    // The identity it was sent is this device's now; named again, the server says linked.
    if (!reloadHook_ || !reloadHook_()) {
        reloaded_ = false;
        fail(QStringLiteral("TRANSFER_FAILED"), 0, false);
    }
}

void LinkController::onDeviceLinked() {
    if (role_ != Role::NewDevice) return;

    // Linked another way (a backup code, 17d-3) while its words waited: they are of no use now, and a
    // link of another device from here would find this one busy.
    if (state_ != State::Finishing) {
        if (state_ != State::Done && state_ != State::Failed) cancel();
        return;
    }

    const DeviceIdentity::Device own = DeviceIdentity::load(session_->dmAccountId(), session_->dmMasterKey());
    clearLink();
    words_.clear();
    setState(State::Done);
    emit linked(own.deviceId, own.name, own.platform);
}

void LinkController::fail(const QString& error, int retryAfterSeconds, bool tellPeer, const QString& endReason) {
    const Role role = role_;
    if (tellPeer) socketManager_->sendLinkEnd(endReason.isEmpty() ? QStringLiteral("ENDED") : endReason);
    clearLink();

    error_ = error;
    retryAfter_ = retryAfterSeconds;
    setState(State::Failed);
    emit failed(error_, retryAfter_);

    // Another device of the account is being linked: asked again a little later, not at once,
    // which would only be refused again.
    if (role == Role::NewDevice && error == QLatin1String("LINK_BUSY")) {
        QPointer<LinkController> self(this);
        QTimer::singleShot(kBusyRetryMs, this, [self] {
            if (self && self->role_ == Role::NewDevice && self->state_ == State::Failed
                && self->error_ == QLatin1String("LINK_BUSY") && !self->session_->isDmDeviceLinked())
                self->startNewDevice();
        });
        return;
    }

    // Words are good for one try: the new device shows a new set at once. Not when another new device
    // of the account took the server's one place for waiting words: new ones here would take it back,
    // and the two would replace each other for ever. The page offers new words instead.
    if (role == Role::NewDevice && !session_->isDmDeviceLinked() && error != QLatin1String("NOT_UNLINKED")
        && error != QLatin1String("DISCONNECTED") && error != QLatin1String("REPLACED"))
        startNewDevice();
}

} // namespace synapsys::controller
