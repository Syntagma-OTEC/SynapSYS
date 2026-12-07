#include "CodeRecoveryController.h"
#include "src/controllers/session/AuthController.h"
#include "src/crypto/SecretWipe.h"

#include <QDebug>
#include <QFutureWatcher>
#include <QScopeGuard>
#include <QtConcurrent/QtConcurrentRun>
#include <sodium.h>

#include <algorithm>
#include <memory>

#include "DevicesController.h"
#include "src/controllers/chat/MessageController.h"
#include "src/sync/SyncLogController.h"
#include "src/controllers/dm/DmIdentityController.h"
#include "src/network/wire/DmWire.h"
#include "src/vault/AccountKeys.h"
#include "src/crypto/DeviceList.h"
#include "src/crypto/DmIdentityService.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/shared/LoginCredential.h"

using synapsys::network::AccountKeys;
using synapsys::network::DeviceList;
using synapsys::network::DmIdentityService;
namespace CodeWraps = synapsys::network::CodeWraps;

namespace synapsys::controller {

namespace {

    qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

    /** @brief What the worker made of a wrap. */
    struct Unwrapped {
        std::optional<CodeWraps::Restored> restored;
        QString error;
    };
}

CodeRecoveryController::CodeRecoveryController(session::ClientSession* session, MessageController* messageController,
                                               network::SocketManager* socketManager, AuthController* auth,
                                               DmIdentityController* identity, QObject* parent)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      socketManager_(socketManager),
      auth_(auth),
      identity_(identity)
{
    Q_ASSERT(session_);
    Q_ASSERT(messageController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(auth_);
    Q_ASSERT(identity_);
}

CodeRecoveryController::~CodeRecoveryController() {
    resetPending();
}

void CodeRecoveryController::connectSignals() {
    connect(messageController_, &MessageController::backupRecoveryAnswered, this, &CodeRecoveryController::onRecoveryAnswered);
    connect(messageController_, &MessageController::recoveryFailed, this, [this](const QString&) {
        submittedAccount_.clear();
        synapsys::crypto::wipeOwned(submittedCode_);
    });
    connect(messageController_, &MessageController::backupCodeOpened, this, &CodeRecoveryController::onCodeOpened);
    connect(messageController_, &MessageController::deviceFrame, this, &CodeRecoveryController::onDeviceFrame);

    // A connection that ends takes what was out with it; an admit token not used yet goes on with the next.
    connect(socketManager_, &network::SocketManager::connectionEnded, this, [this] {
        fetching_ = false;
        publishing_ = false;
        openWaiting_ = false;
        if (prefetch_ == Prefetch::Asked) prefetch_ = Prefetch::None;
        if (state_ == State::Opening) fail(QStringLiteral("DISCONNECTED"));
    });
}

void CodeRecoveryController::setDevices(DevicesController* devices) {
    devices_ = devices;
    if (!devices_) return;

    // The rest of the removal that made room: through, or wanting the password (again).
    connect(devices_, &DevicesController::removed, this, [this](const QString& id) {
        if (id != roomFor_) return;
        followUp_ = false;
        roomFor_.clear();
    });
    connect(devices_, &DevicesController::failed, this, [this](const QString& action, const QString& error) {
        if (!followUp_ || action != QLatin1String("remove")) return;
        followUp_ = false;
        qWarning() << "Recovery with a backup code: the removal that made room did not finish:" << error;
        if (error == QLatin1String("WRONG_PASSWORD") || error == QLatin1String("NO_CREDENTIAL"))
            emit roomPasswordWanted(roomFor_);
    });
}

void CodeRecoveryController::setSyncLog(SyncLogController* sync) {
    sync_ = sync;
    if (!sync_) return;
    connect(sync_, &SyncLogController::readProgress, this, &CodeRecoveryController::onReadProgress);
    connect(sync_, &SyncLogController::firstReadDone, this, &CodeRecoveryController::onFirstReadDone);
}

bool CodeRecoveryController::busy() const {
    return state_ == State::Opening || state_ == State::Unwrapping || state_ == State::Admitting || state_ == State::Restoring;
}

bool CodeRecoveryController::restoring() const {
    return state_ == State::Unwrapping || state_ == State::Admitting || state_ == State::Restoring || state_ == State::Done;
}

int CodeRecoveryController::percent() const {
    if (state_ == State::Done) return 100;
    return state_ == State::Restoring ? percent_ : -1;
}

bool CodeRecoveryController::holdsRecovery() const {
    return held_.has_value() || heldNoWrap_;
}

bool CodeRecoveryController::takeSpentCodeLine() {
    return std::exchange(spentLine_, false);
}

bool CodeRecoveryController::roomPasswordNeeded() const {
    return roomNeeded() && !socketManager_->account().hasLoginCredential();
}

QHash<QString, qint64> CodeRecoveryController::lastActiveWith(const QHash<QString, qint64>& fetched) const {
    QHash<QString, qint64> out = helloLastActive_;
    for (auto it = fetched.constBegin(); it != fetched.constEnd(); ++it) out.insert(it.key(), it.value());
    return out;
}

void CodeRecoveryController::showStateForTests(State state, int percent, const QString& error) {
    percent_ = percent;
    error_ = error;
    failedIn_ = State::Unwrapping;
    state_ = state;
    emit stateChanged(state_);
    emit progressChanged();
    if (!error.isEmpty()) emit failed(error);
}

void CodeRecoveryController::setState(State state) {
    if (state_ == state) return;
    state_ = state;
    emit stateChanged(state_);
}

void CodeRecoveryController::fail(const QString& error) {
    qWarning() << "Recovery with a backup code:" << error;
    error_ = error;
    failedIn_ = state_;
    fetching_ = publishing_ = openWaiting_ = deriving_ = false;

    // Whatever it held goes, on every path: the token, the code, what it opened, the password's credential.
    synapsys::crypto::wipeOwned(admit_);
    admitAtMs_ = 0;
    synapsys::crypto::wipeOwned(openCode_);
    synapsys::crypto::wipeOwned(credential_);
    if (restored_) restored_->wipe();
    restored_.reset();
    installed_ = false;
    roomFor_.clear();
    setState(State::Failed);
    emit failed(error);
}

void CodeRecoveryController::clearError() {
    if (state_ != State::Failed) return;
    error_.clear();
    setState(State::Idle);
}

void CodeRecoveryController::wipeHeld() {
    heldAccount_.clear();
    synapsys::crypto::wipeOwned(heldCode_);
    if (held_) held_->wipe();
    held_.reset();
    heldAtMs_ = 0;
    heldNoWrap_ = false;
}

void CodeRecoveryController::resetPending(bool keepHeld) {
    ++generation_;
    submittedAccount_.clear();
    synapsys::crypto::wipeOwned(submittedCode_);
    if (!keepHeld) wipeHeld();
    synapsys::crypto::wipeOwned(openCode_);
    synapsys::crypto::wipeOwned(admit_);
    admitAtMs_ = 0;
    synapsys::crypto::wipeOwned(credential_);
    if (restored_) restored_->wipe();
    restored_.reset();
    installed_ = followUp_ = openWaiting_ = deriving_ = false;
    prefetch_ = Prefetch::None;
    prefetchRoom_ = DeviceList::Room{};
    roomFor_.clear();
    helloLastActive_.clear();
    fromRecovery_ = fetching_ = publishing_ = retriedStale_ = spentLine_ = false;
    percent_ = -1;
    error_.clear();
    state_ = State::Idle;
}

// --- The two ways in ---

void CodeRecoveryController::prepareCodeOpen() {
    if (busy() || prefetch_ == Prefetch::Asked || session_->dmAccountId().isEmpty()) return;

    // The list first, as the server holds it: a full one is known before any code is spent (K4).
    prefetchRoom_ = DeviceList::Room{};
    prefetch_ = socketManager_->requestDeviceList(QString::number(session_->user().userId())) ? Prefetch::Asked
                                                                                               : Prefetch::None;
}

void CodeRecoveryController::onPrefetched(const QJsonObject& answer) {
    prefetch_ = Prefetch::Done;
    const QString own = QString::number(session_->user().userId());

    // Signed by the server as the one on file; the identity that signed it is not here yet (the code opens it).
    // What it says only decides whether a password is asked for and whether to stop before spending a code:
    // the list is checked under the identity before anything is published.
    const auto parsed = answer.value("status").toString() == QLatin1String("success") ? dmwire::parseListAnswer(answer)
                                                                                        : std::nullopt;
    if (parsed && parsed->userId == own && dmwire::listAnswerSigned(*parsed, socketManager_->currentServerIdentityKey()))
        prefetchRoom_ = DeviceList::roomFor(parsed->list.ids, lastActiveWith(parsed->lastActive), identity_->maxDevices(),
                                            session_->dmDeviceId());
    emit roomChanged();

    if (openWaiting_) {
        openWaiting_ = false;
        continueOpen();
    }
}

bool CodeRecoveryController::openWithCode(const QString& code, const QString& password) {
    if (busy() || session_->dmAccountId().isEmpty()) return false;

    error_.clear();
    synapsys::crypto::wipeOwned(openCode_);
    synapsys::crypto::wipeOwned(credential_);
    openCode_ = synapsys::auth::normalizedBackupCode(code);
    fromRecovery_ = false;
    setState(State::Opening);

    // The password typed for making room: its credential, off this thread, before the code goes.
    if (!password.isEmpty()) {
        deriving_ = true;
        const quint64 generation = generation_;
        auth_->credentialsFor({ password }, this, [this, generation](QStringList hashes) {
            if (generation != generation_ || state_ != State::Opening || !deriving_) {
                for (QString& h : hashes) synapsys::crypto::wipeOwned(h);
                return;
            }
            deriving_ = false;
            if (hashes.size() != 1 || hashes.first().isEmpty()) {
                fail(QStringLiteral("NO_CREDENTIAL"));
                return;
            }
            credential_ = hashes.first();
            continueOpen();
        });
    }
    continueOpen();
    return state_ != State::Failed;
}

void CodeRecoveryController::continueOpen() {
    if (state_ != State::Opening || openCode_.isEmpty() || deriving_) return;

    // The list asked for when the pop-up opened: its answer first.
    if (prefetch_ == Prefetch::Asked) {
        openWaiting_ = true;
        return;
    }

    // Full, and nothing can make room: refused here, and the code stays unspent.
    if (prefetchRoom_.needed && !prefetchRoom_.possible) {
        fail(QStringLiteral("TOO_MANY_DEVICES"));
        return;
    }

    // Not a code at all: answered by the socket as the server would (INVALID_CODE). Nothing went: said so.
    if (!socketManager_->account().sendBackupCodeOpen(openCode_)) fail(QStringLiteral("DISCONNECTED"));
}

void CodeRecoveryController::noteRecoverySubmitted(const QString& accountId, const QString& code) {
    submittedAccount_ = accountId;
    synapsys::crypto::wipeOwned(submittedCode_);
    submittedCode_ = synapsys::auth::normalizedBackupCode(code);
}

void CodeRecoveryController::onRecoveryAnswered(const QJsonObject& answer) {
    if (submittedCode_.isEmpty()) return;

    // The code and what it opened, held until the sign-in with the new password finds this device unlinked.
    wipeHeld();
    heldAccount_ = submittedAccount_;
    heldCode_ = submittedCode_;
    submittedCode_.clear();
    submittedAccount_.clear();
    heldAtMs_ = nowMs();
    held_ = CodeWraps::Opening::fromJson(answer);

    // A code from before recovery on any device: the account is back, its history is not here.
    if (!held_) {
        synapsys::crypto::wipeOwned(heldCode_);
        heldNoWrap_ = true;
    }
}

void CodeRecoveryController::onDeviceUnlinked() {
    const QString account = session_->dmAccountId();
    if (account.isEmpty()) return;

    // An admit token not used yet (the connection ended halfway): the list goes again.
    if (state_ == State::Admitting && !admit_.isEmpty() && nowMs() - admitAtMs_ < kHeldForMs) {
        fetchList();
        return;
    }

    // A: the wrap the recovery answer handed out, for this account, while it is good.
    if (heldNoWrap_) {
        wipeHeld();
        fail(QStringLiteral("NO_WRAP"));
        return;
    }
    if (!held_ || busy()) return;
    if (heldAccount_.compare(account, Qt::CaseInsensitive) != 0 || nowMs() - heldAtMs_ >= kHeldForMs) {
        wipeHeld();
        return;
    }

    CodeWraps::Opening opening = *held_;
    QString code = std::exchange(heldCode_, QString());
    fromRecovery_ = true;
    held_.reset();
    heldAccount_.clear();
    unwrap(opening, code);
    synapsys::crypto::wipeOwned(code);
    opening.wipe();
}

void CodeRecoveryController::onCodeOpened(const QJsonObject& answer) {
    if (state_ != State::Opening) return;

    QString code = std::exchange(openCode_, QString());
    std::optional<CodeWraps::Opening> opening = CodeWraps::Opening::fromJson(answer);
    if (!opening) {
        synapsys::crypto::wipeOwned(code);
        const QString error = answer.value("error").toString();
        fail(error.isEmpty() ? QStringLiteral("BAD_WRAP") : error);
        return;
    }
    unwrap(*opening, code);
    synapsys::crypto::wipeOwned(code);
    opening->wipe();
}

// --- Through ---

void CodeRecoveryController::unwrap(const CodeWraps::Opening& opening, const QString& code) {
    setState(State::Unwrapping);
    percent_ = -1;
    emit progressChanged();

    // The admit token stays here; the rest goes to the worker, which wipes it.
    synapsys::crypto::wipeOwned(admit_);
    admit_ = QByteArray(opening.admit.constData(), opening.admit.size());
    admitAtMs_ = nowMs();

    auto typed = std::make_shared<QString>(code.constData(), code.size());
    auto wrap = std::make_shared<CodeWraps::Opening>(opening);
    wrap->admit.clear();
    const QByteArray serverKey = socketManager_->currentServerIdentityKey();
    const quint64 userId = session_->user().userId();
    const quint64 generation = generation_;

    auto* watcher = new QFutureWatcher<Unwrapped>(this);
    connect(watcher, &QFutureWatcher<Unwrapped>::finished, this, [this, watcher, generation] {
        Unwrapped out = watcher->future().takeResult();
        watcher->deleteLater();
        const auto wipeOut = qScopeGuard([&out] { if (out.restored) out.restored->wipe(); });

        // A logout since: nothing of it is this session's.
        if (generation != generation_ || state_ != State::Unwrapping) return;
        if (!out.error.isEmpty()) {
            fail(out.error);
            return;
        }
        install(*out.restored);
    });
    watcher->setFuture(QtConcurrent::run([typed, wrap, serverKey, userId] {
        Unwrapped out;
        std::optional<QByteArray> ck;
        try {
            ck = CodeWraps::openCk(*typed, wrap->wrap, wrap->slot, serverKey, userId);
        } catch (const std::exception& e) {
            qWarning() << "Recovery with a backup code: the code's key could not be derived:" << e.what();
        }
        synapsys::crypto::wipeOwned(*typed);
        if (!ck) {
            out.error = QStringLiteral("BAD_WRAP");
            return out;
        }

        std::optional<QByteArray> plain = CodeWraps::openKeyring(*ck, wrap->keyring.blob, wrap->keyring.version, serverKey, userId);
        synapsys::crypto::wipeOwned(*ck);
        if (!plain) {
            out.error = QStringLiteral("BAD_WRAP");
            return out;
        }
        out.restored = CodeWraps::parseKeyringPlaintext(*plain);
        synapsys::crypto::wipeOwned(*plain);

        // The keys, and the identity the list is signed with: without it nothing comes here.
        if (!out.restored) out.error = QStringLiteral("BAD_WRAP");
        else if (!out.restored->identity) out.error = QStringLiteral("NO_IDENT");
        return out;
    }));
}

void CodeRecoveryController::install(CodeWraps::Restored& restored) {
    if (session_->dmAccountId().isEmpty() || session_->dmMasterKey().isEmpty()) {
        fail(QStringLiteral("NO_VAULT"));
        return;
    }

    // A linked device holds the account's keys already: what a code opened never replaces them.
    if (identity_->deviceState() == DmIdentityController::DeviceState::Linked) {
        fail(QStringLiteral("ALREADY_LINKED"));
        return;
    }

    // Held, not written: the list must check out under the identity first (K5).
    if (restored_) restored_->wipe();
    restored_ = std::move(restored);
    restored = CodeWraps::Restored{};
    installed_ = false;

    setState(State::Admitting);
    retriedStale_ = false;
    fetchList();
}

void CodeRecoveryController::fetchList() {
    if (fetching_ || publishing_) return;

    // Not sent (no signed-in connection): the next connection's unlinked HELLO asks again.
    fetching_ = socketManager_->requestDeviceList(QString::number(session_->user().userId()));
}

bool CodeRecoveryController::writeRestored() {
    const QString account = session_->dmAccountId();
    const QByteArray masterKey = session_->dmMasterKey();
    if (!restored_ || !restored_->identity || account.isEmpty() || masterKey.isEmpty()) {
        fail(QStringLiteral("NO_VAULT"));
        return false;
    }
    if (identity_->deviceState() == DmIdentityController::DeviceState::Linked) {
        fail(QStringLiteral("ALREADY_LINKED"));
        return false;
    }

    // The keys first, with every SK: whatever an unlinked device held for the account is no pair of its.
    AccountKeys::remove(account);
    if (!AccountKeys::import(account, masterKey, restored_->keys)) {
        fail(QStringLiteral("WRITE_FAILED"));
        return false;
    }

    // The identity, in place of the one this new vault made, and in the session.
    try {
        if (!DmIdentityService::store(account, masterKey, *restored_->identity)) {
            fail(QStringLiteral("NO_IDENT"));
            return false;
        }
    } catch (const std::exception& e) {
        qWarning() << "Recovery with a backup code: the identity could not be kept:" << e.what();
        fail(QStringLiteral("WRITE_FAILED"));
        return false;
    }
    identity_->adoptRecoveredIdentity();
    const QJsonObject gate = restored_->gate;
    restored_->wipe();
    restored_.reset();
    installed_ = true;

    // Whatever the sync log kept here (a removal earlier this session) goes: it reads from its start (K3),
    // knowing who wrote to it as the keyring says (devices removed since this one's list was made too).
    if (sync_) {
        sync_->forgetLog();
        if (!gate.isEmpty()) sync_->takeSeed(gate);
    }
    return true;
}

void CodeRecoveryController::onDeviceFrame(quint32 magic, const QJsonObject& obj) {
    const QString own = QString::number(session_->user().userId());

    // When the server last saw each device, as the unlinked HELLO says: whose place a full list gives up.
    if (magic == MAGIC_DEVICE_HELLO_RESPONSE && obj.value("state").toString() == QLatin1String("unlinked"))
        helloLastActive_ = dmwire::lastActiveOf(obj);

    // B: the list fetched before a code is spent.
    if (magic == MAGIC_DEVICE_LIST_FETCH_RESPONSE && prefetch_ == Prefetch::Asked
        && (state_ == State::Idle || state_ == State::Opening || state_ == State::Failed)) {
        if (!obj.value("userId").toString().isEmpty() && obj.value("userId").toString() != own) return;
        onPrefetched(obj);
        return;
    }

    if (state_ != State::Admitting) return;

    // Linked already (the list went through, its answer lost with a connection): the token is spent.
    if (magic == MAGIC_DEVICE_HELLO_RESPONSE && obj.value("state").toString() == QLatin1String("linked")) {
        synapsys::crypto::wipeOwned(admit_);
        fetching_ = publishing_ = false;
        if (!installed_) {
            fail(QStringLiteral("ALREADY_LINKED"));
            return;
        }
        percent_ = -1;
        setState(State::Restoring);
        emit progressChanged();
        return;
    }

    if (magic == MAGIC_DEVICE_LIST_FETCH_RESPONSE && fetching_) {
        if (!obj.value("userId").toString().isEmpty() && obj.value("userId").toString() != own) return;
        fetching_ = false;
        onAdmitList(obj);
        return;
    }

    if (magic == MAGIC_DEVICE_LIST_PUBLISH_RESPONSE && publishing_) {
        publishing_ = false;
        if (obj.value("status").toString() != QLatin1String("success")) {
            const QString error = obj.value("error").toString(QStringLiteral("SERVER_ERROR"));

            // Another device changed the list meanwhile: once more on top of the new one.
            if (error == QLatin1String("STALE_VERSION") && !retriedStale_) {
                retriedStale_ = true;
                roomFor_.clear();
                fetchList();
                return;
            }
            fail(error);
            return;
        }

        // On the list: the token is spent, and HELLO now answers linked; the log is read from its start.
        synapsys::crypto::wipeOwned(admit_);
        percent_ = -1;
        setState(State::Restoring);
        emit progressChanged();
        identity_->sendHelloAgain();
    }
}

void CodeRecoveryController::onAdmitList(const QJsonObject& answer) {
    const QString own = QString::number(session_->user().userId());
    const QByteArray serverKey = socketManager_->currentServerIdentityKey();

    // The identity it must be signed by: the one the code opened, or, once written, the session's.
    QByteArray signKey;
    quint32 keysVersion = 0;
    if (installed_) {
        signKey = session_->dmIdentity().signPublicKey;
        AccountKeys::Keys held = AccountKeys::load(session_->dmAccountId(), session_->dmMasterKey());
        keysVersion = held.isValid() ? held.version : 0;
        held.wipe();
    } else if (restored_ && restored_->identity) {
        signKey = restored_->identity->signPublicKey;
        keysVersion = restored_->keys.version;
    }

    // The list as the server holds it, signed by the server as its answer and by that identity, and no
    // older than the keys (they came with a list of their version): else nothing is written (K5).
    const auto parsed = answer.value("status").toString() == QLatin1String("success") ? dmwire::parseListAnswer(answer)
                                                                                        : std::nullopt;
    if (!parsed || signKey.isEmpty() || !dmwire::listAnswerSigned(*parsed, serverKey)
        || !parsed->list.admitsRecovery(signKey, serverKey, own, keysVersion)) {
        fail(QStringLiteral("BAD_LIST"));
        return;
    }

    // Checked: what the code opened is kept now, before the list with this device on it goes.
    if (!installed_ && !writeRestored()) return;
    publishWithSelf(parsed->list, parsed->lastActive);
}

void CodeRecoveryController::publishWithSelf(const DeviceList& stored, const QHash<QString, qint64>& lastActive) {
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    const QString self = session_->dmDeviceId();
    const QByteArray serverKey = socketManager_->currentServerIdentityKey();
    const auto& identity = session_->dmIdentity();

    // On it already (the list went through, its answer lost): HELLO says so.
    if (stored.ids.contains(self)) {
        synapsys::crypto::wipeOwned(admit_);
        percent_ = -1;
        setState(State::Restoring);
        emit progressChanged();
        identity_->sendHelloAgain();
        return;
    }

    // Full: the device the server saw longest ago makes room, in this same list (E1); none can: refused
    // here, before anything is signed (K4).
    const DeviceList::Room room = DeviceList::roomFor(stored.ids, lastActiveWith(lastActive), identity_->maxDevices(), self);
    if (room.needed && !room.possible) {
        fail(QStringLiteral("TOO_MANY_DEVICES"));
        return;
    }

    // Exactly that list, one version up, with this device added (and the one making room gone): nothing
    // else is what the token allows.
    DeviceList next;
    next.version = stored.version + 1;
    next.ids = stored.ids;
    if (room.needed) next.ids.removeAll(room.removed);
    next.ids.append(self);
    if (!next.sign(identity.signPrivateKey, serverKey, own)) {
        fail(QStringLiteral("BAD_LIST"));
        return;
    }

    // Seen here first, so the linked HELLO that follows finds it no older than what this device holds.
    DeviceList::remember(account, own, session_->dmMasterKey(), stored);
    roomFor_ = room.needed ? room.removed : QString();
    if (room.needed) qInfo() << "Recovery with a backup code: the account's list is full; the device seen longest ago makes room";

    // The device that makes room wrote to the log while listed: the read that follows takes it as a writer,
    // though the list this device joins no longer has it.
    if (sync_) sync_->takeRecoveryList(room.needed ? stored.ids : QStringList());
    publishing_ = true;
    socketManager_->sendDeviceListPublish(next.toJson(), room.needed ? QStringList{ room.removed } : QStringList(), admit_);
}

// --- The history ---

void CodeRecoveryController::onReadProgress(qint64 bytesRead, qint64 bytesTotal) {
    if (state_ != State::Restoring) return;
    percent_ = bytesTotal > 0 ? static_cast<int>(std::clamp<qint64>(bytesRead * 100 / bytesTotal, 0, 99)) : -1;
    emit progressChanged();
}

void CodeRecoveryController::onFirstReadDone() {
    if (state_ != State::Restoring) return;
    percent_ = 100;
    setState(State::Done);
    emit progressChanged();
    qInfo() << "Recovery with a backup code: the account and its history are on this device";

    finishCodes();
    emit restored();
}

void CodeRecoveryController::finishCodes() {
    // The password for what follows: typed with the code (B), or the sign-in's.
    QString credential = credential_.isEmpty() ? socketManager_->account().takeLoginCredential() : std::exchange(credential_, QString());
    const auto wipeCredential = qScopeGuard([&credential] { synapsys::crypto::wipeOwned(credential); });

    // A device made room: it knew the code key, which opens the keyring wrap, so the rest of a removal
    // follows (new SK and CK, codes wrapping them, the keys to the others); its codes page says it made
    // room, and in B that the code used is spent (A's sign-in said so already).
    if (!roomFor_.isEmpty()) {
        spentLine_ = !fromRecovery_;
        if (credential.isEmpty() || !devices_) {
            spentLine_ = false;
            emit roomPasswordWanted(roomFor_);
            return;
        }
        followUp_ = true;
        if (!devices_->completeRemoval(roomFor_, credential) && followUp_) {
            followUp_ = false;
            spentLine_ = false;
            qWarning() << "Recovery with a backup code: the removal that made room could not start";
        }
        return;
    }

    // The code used is spent: a fresh set, unless the sign-in after a recovery issued one already (A;
    // its page says the code is spent).
    const bool provisioned = fromRecovery_ && provisioningDue_ && provisioningDue_();
    if (!provisioned && !credential.isEmpty()) {
        spentLine_ = true;
        socketManager_->account().sendBackupCodeRegenerate(credential);
    } else if (!provisioned) {
        qInfo() << "Recovery with a backup code: no password at hand for a fresh set of codes";
    }
}

} // namespace synapsys::controller
