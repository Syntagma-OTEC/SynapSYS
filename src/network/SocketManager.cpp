#include "SocketManager.h"
#include "src/crypto/SecretWipe.h"
#include "src/prefs/LoginHints.h"
#include "src/content/MessageMarkup.h"

#include <QJsonArray>

#include <QFutureWatcher>
#include <QScopeGuard>
#include <QtConcurrent/QtConcurrentRun>
#include <QApplication>
#include <QRegularExpression>
#include <QSettings>

#include "src/model/Message.h"
#include "src/shared/NCCrypt.h"

#include "src/crypto/Bip39.h"
#include "src/shared/LoginCredential.h"
#include "src/store/KnownAccounts.h"
#include "src/vault/LocalVault.h"
#include "src/store/dm/DmSessionStore.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/store/KeyLogStore.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/network/wire/DmWire.h"
#include "src/content/TextSanitize.h"
#include <QDebug>
#include <memory>
#include <sodium.h>

#if defined(_WIN32)
#include <mstcpip.h>
#elif defined(Q_OS_UNIX)
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#endif

using synapsys::model::Message;
using synapsys::network::SocketManager;
using namespace synapsys::crypto;

namespace {
    /**
     * @brief Has the kernel probe an idle connection, so a link that died silently is noticed.
     *
     * A dropped wifi, an expired NAT mapping or a host that went away sends
     * no FIN, and what is written meanwhile only lands in the send buffer.
     * Idle 30 s, then a probe every 10 s: gone after about a minute, which
     * ends in errorOccurred and so in the reconnect.
     */
    void tuneKeepAlive(QTcpSocket* socket) {
        socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);

        const qintptr descriptor = socket->socketDescriptor();
        if (descriptor < 0) return;

#if defined(_WIN32)
        // The probe count is fixed by the system there.
        tcp_keepalive alive{};
        alive.onoff             = 1;
        alive.keepalivetime     = 30000;
        alive.keepaliveinterval = 10000;
        DWORD returned = 0;
        WSAIoctl(static_cast<SOCKET>(descriptor), SIO_KEEPALIVE_VALS, &alive, sizeof(alive),
                 nullptr, 0, &returned, nullptr, nullptr);
#elif defined(Q_OS_UNIX)
        const int fd = static_cast<int>(descriptor);
        const int idle = 30, interval = 10, count = 3;
#if defined(TCP_KEEPIDLE)
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
#elif defined(TCP_KEEPALIVE)
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &idle, sizeof(idle));
#endif
#if defined(TCP_KEEPINTVL)
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
#endif
#if defined(TCP_KEEPCNT)
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
#endif
#endif
    }

    /** @brief The server's id of the set whose verifiers are @p verifiers (CodeWraps::setIdOf()). */
    QByteArray setIdFor(const QJsonArray& verifiers) {
        QStringList hex;
        for (const QJsonValue& v : verifiers) hex << v.toString();
        return synapsys::network::CodeWraps::setIdOf(hex);
    }

    /** @brief The verifiers the server is given for @p codes. */
    QJsonArray verifiersOf(const QStringList& codes) {
        QJsonArray out;
        for (const QString& code : codes) out.append(synapsys::auth::backupCodeVerifier(code));
        return out;
    }
}

namespace {
    /** @brief Most bytes held from a server that has not yet proved who it is. */
    constexpr int kMaxHandshakeBytes = 4 * 1024 * 1024;

    /**
     * @brief Most bytes held before the key is agreed.
     *
     * All that comes then is the server's ephemeral key and its version, or
     * a refusal, a few hundred bytes. The whole buffer is parsed again with
     * every read, so it is kept small.
     */
    constexpr int kMaxPreKeyBytes = 16 * 1024;

    /**
     * @brief Most frames waiting to be handed on.
     *
     * The queue only grows while a handler waits for the user; a server that
     * sends this much meanwhile is flooding, and the connection ends.
     */
    constexpr int kMaxPendingFrames = 20000;

    /** @brief Most bytes of frames waiting to be handed on, for the same reason. */
    constexpr qint64 kMaxPendingBytes = 64LL * 1024 * 1024;
}

SocketManager::~SocketManager() {
    disconnectFromServer();
}

SocketManager::SocketManager(MessageController* messageController, QObject* parent)
    : QObject(parent), socket(nullptr), messageController(messageController)
{
    // Wired once: MessageController outlives every socket, so connecting these
    // per connection attempt added a handler each time.
    // The codes are made here and never sent, so it is here that they are
    // handed on once the server has taken their verifiers.
    connect(messageController, &MessageController::registerSuccessful, this,
        [this](const User& user, const QString& accountId) {
            registeredSalt_ = pendingRegisterSalt_;
            registeredUsername_ = user.username();
            pendingRegisterSalt_.clear();
            lastCodeSetId_ = pendingSetId_;
            emit registrationComplete(user, accountId, pendingBackupCodes_, pendingMnemonic);
            wipePendingBackupCodes();
        }
    );
    connect(messageController, &MessageController::registerFailed, this,
            [this](const QString&) { wipePendingBackupCodes(); });

    // What the server says of the account's code after it was set or its extra sign-in removed.
    connect(messageController, &MessageController::apoptosisAnswered, this,
        [this](bool ok, const QJsonObject& state, const QString& error) {
            if (ok) {
                synapsys::crypto::wipeOwned(apoptosisCredential_);
                apoptosisState_ = state;
                emit apoptosisStateChanged(apoptosisState_);
            }
            emit apoptosisAnswered(ok, error);
        }
    );

    connect(messageController, &MessageController::recoveryProvisionAccepted, this,
        [this]() {
            lastCodesWrapped_ = pendingCodesWrapped_;
            lastCodeSetId_ = pendingSetId_;
            emit recoveryProvisioned(pendingBackupCodes_, pendingMnemonic);
            wipePendingBackupCodes();
        }
    );
    connect(messageController, &MessageController::recoveryProvisionFailed, this,
            [this](const QString&) { wipePendingBackupCodes(); });

    connect(messageController, &MessageController::backupCodeRegenerationAccepted, this,
        [this]() {
            lastCodesWrapped_ = pendingCodesWrapped_;
            lastCodeSetId_ = pendingSetId_;
            emit backupCodesIssued(pendingBackupCodes_);
            wipePendingBackupCodes();
        }
    );
    connect(messageController, &MessageController::backupCodeRegenerationFailed, this,
            [this](const QString&) { wipePendingBackupCodes(); });

    connect(messageController, &MessageController::loginSuccessful, this,
            [this](const User&) { onLoginSucceeded(); });
    connect(messageController, &MessageController::loginFailed, this,
            [this](const QString&) { synapsys::crypto::wipeOwned(pendingCredential_); synapsys::crypto::wipeOwned(pendingLegacyCredential_); pendingLoginSalt_.clear(); });

    // A password changed in this session is what a retry logs back in with.
    connect(messageController, &MessageController::updateSuccessful, this, [this](const User&) {
        if (pendingNewCredential_.isEmpty()) return;

        // Not kept where a retry resumes instead: the session's chain of
        // resume tokens outlasts its own password change.
        synapsys::crypto::wipeOwned(sessionPasswordHash_);
        synapsys::crypto::wipeOwned(sessionLegacyCredential_);  // A new password has no credential from before protocol 53.
        if (sessionResumeToken_.isEmpty()) sessionPasswordHash_ = pendingNewCredential_;
        else synapsys::crypto::wipeOwned(pendingNewCredential_);
        pendingNewCredential_.clear();
    });
    connect(messageController, &MessageController::updateFailed, this,
            [this](const QString&) { synapsys::crypto::wipeOwned(pendingNewCredential_); });

    connect(messageController, &MessageController::forcedDisconnectReceived, this,
        [this](const QString& reasonCode) {
            // Only the server's own verdicts: forcedDisconnectReceived also carries
            // local errors raised while a retry is in flight.
            if (reasonCode == QLatin1String("KICKED_BY_ADMIN") ||
                reasonCode == QLatin1String("BANNED_BY_ADMIN") ||
                reasonCode == QLatin1String("ACCOUNT_DELETED") ||
                reasonCode == QLatin1String("PASSWORD_CHANGED") ||
                reasonCode == QLatin1String("SESSION_REVOKED") ||
                reasonCode == QLatin1String("DEVICE_ELSEWHERE") ||
                reasonCode == QLatin1String("DEVICE_REMOVED")) {
                disarmReconnect();
                endedByServer_ = true;
            }
        }
    );

    resolver_ = new EndpointResolver(this);

    endpointTimer_ = new QTimer(this);
    endpointTimer_->setSingleShot(true);
    // An endpoint that has not answered in time is left for the next one.
    connect(endpointTimer_, &QTimer::timeout, this, [this] {
        if (!socket || reachedServer_) return;
        if (!tryNextEndpoint()) return;

        socket->abort();
    });

    setupTimer_ = new QTimer(this);
    setupTimer_->setSingleShot(true);
    setupTimer_->setInterval(kSetupSilenceMs);
    connect(setupTimer_, &QTimer::timeout, this, &SocketManager::onSetupSilent);
}

void SocketManager::setEndpointResolver(EndpointResolver* resolver) {
    teardownSocket();

    delete resolver_;
    resolver_ = resolver;
    resolver_->setParent(this);
}

void SocketManager::connectAndAuthenticate(
    const QString& serverId, const QString& host, quint16 port,
    PostHandshakeAction action,
    const QString& username,
    const QString& password,
    const QString& inviteCode
) {
    // The user chose this, so whatever we were trying to get back to is over.
    disarmReconnect();
    beginConnection(serverId, host, port, action, username, password, QString(), inviteCode);
}

void SocketManager::connectWithCredential(const QString& serverId, const QString& host, quint16 port,
                                          const QString& username, const QString& credential) {
    disarmReconnect();
    beginConnection(serverId, host, port, PostHandshakeAction::Login, username, QString(), credential, QString());
}

void SocketManager::connectWithResumeToken(const QString& serverId, const QString& host, quint16 port,
                                           const QString& username, const QString& token) {
    disarmReconnect();
    beginConnection(serverId, host, port, PostHandshakeAction::Login, username, QString(), QString(), QString(), token);
}

void SocketManager::beginConnection(
    const QString& serverId, const QString& host, quint16 port,
    PostHandshakeAction action,
    const QString& username,
    const QString& password,
    const QString& credential,
    const QString& inviteCode,
    const QString& resumeToken
) {
    teardownSocket();
    endedByServer_ = false;

    if (secureLayer) {
        delete secureLayer;
        secureLayer = nullptr;
    }

    sessionReady = false;
    keyAgreed_ = false;
    handshakeCompleted = false;
    apoptosisArmed_ = false;
    rxBuffer.clear();
    clientNonce.clear();

    currentServerId = serverId;
    currentHost = host;
    currentPort = port;
    pendingServerEphemeralPub.clear();
    pendingServerIdentityKey.clear();
    pendingServerName.clear();
    pendingInviteCode = inviteCode;

    try {
        secureLayer = new SecureLayer();
    } catch (const std::exception& e) {
        qWarning() << "SecureLayer creation failed:" << e.what();
        messageController->processMessage("ERROR: Crypto init failed", MAGIC_ERROR);
        return;
    }

    socket = new QTcpSocket(this);
    // Bounded until the server has proved who it is: while the trust
    // question is up, what it sends waits in the kernel, not in this process.
    socket->setReadBufferSize(kMaxHandshakeBytes);

    handshakeCompleted  = false;
    pendingAction       = action;
    quietProbe_         = action == PostHandshakeAction::Probe;
    pendingUsername     = username;
    synapsys::crypto::wipeOwned(pendingPassword_);
    synapsys::crypto::wipeOwned(pendingCredential_);
    synapsys::crypto::wipeOwned(pendingLegacyCredential_);
    pendingPassword_    = password;
    pendingCredential_  = credential;
    pendingResumeToken_ = resumeToken;
    pendingByPassword_  = false;
    pendingLoginSalt_.clear();

    connect(socket, &QTcpSocket::connected, this, [this]() {
        qDebug() << "Socket connected";

        // Found: whatever happens from here on is this server's, and no
        // other endpoint is tried for it.
        reachedServer_ = true;
        endpointTimer_->stop();
        tuneKeepAlive(socket);

        // From here the server has to keep answering until the sign-in is
        // through; one that completes the handshake and then says nothing
        // would otherwise hold the login page (or a reconnect) for ever.
        setupTimer_->start();
        const Endpoint& reached = endpoints_.at(endpointIndex_);
        emit endpointReached(currentServerId, reached.host, reached.port);

        // Room for the attachment chunks in flight, so writing one hands it to
        // the kernel and returns instead of holding the UI until it has gone.
        socket->setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 1024 * 1024);

        clientNonce.resize(32);
        randombytes_buf(clientNonce.data(), clientNonce.size());

        QJsonObject handshake;
        handshake["type"]   = "HANDSHAKE";
        handshake["pubkey"] = QString::fromLatin1(secureLayer->getPublicKey().toBase64());
        handshake["nonce"]  = QString::fromLatin1(clientNonce.toBase64());
        QByteArray hsData = QJsonDocument(handshake).toJson(QJsonDocument::Compact);
        socket->write(hsData);
    });

    connect(socket, &QTcpSocket::readyRead, this, [this]() {
        rxBuffer.append(socket->readAll());

        // Heard from: the silence starts over (only while it is being watched).
        if (setupTimer_->isActive()) setupTimer_->start();

        if (!keyAgreed_) {
            // Before the identity is checked the peer is nobody in particular,
            // and what it may make this side hold is bounded: the answer to
            // the handshake is well under this, and anything larger is not one.
            if (rxBuffer.size() > kMaxPreKeyBytes) {
                qWarning() << "Dropping the connection - too much data before a handshake";
                endBeforeSession(QStringLiteral("The server did not complete the handshake."));
                return;
            }

            QJsonDocument doc = QJsonDocument::fromJson(rxBuffer);
            if (!doc.isNull() && doc.isObject()) {
                auto obj = doc.object();

                // Pre-handshake refusal, so plain JSON: no session key exists yet.
                if (obj.value("type").toString() == "SERVER_FULL") {
                    endBeforeSession(QCoreApplication::translate("SocketManager", "errorMsg.serverFull"));
                    return;
                }

                if (obj.value("type").toString() == "HANDSHAKE_OK" && obj.contains("pubkey")) {
                    // Who the server is comes inside the session, so all
                    // that is here is the version and its ephemeral key. The
                    // version is in the transcript the server signs, so a
                    // relay cannot announce an older protocol on its behalf.
                    const int proto = obj.value("proto").toInt(-1);
                    if (proto != static_cast<int>(kProtocolVersion)) {
                        qWarning() << "Server speaks protocol" << proto << "; this client speaks" << kProtocolVersion;
                        endBeforeSession(tr("The server speaks a different protocol version. Refusing to connect."), true);
                        return;
                    }

                    const QByteArray serverPub = QByteArray::fromBase64(obj.value("pubkey").toString().toLatin1());
                    try {
                        secureLayer->deriveSessionKey(serverPub);
                    } catch (const std::exception& e) {
                        qWarning() << "DH key derivation failed:" << e.what();
                        endBeforeSession(QString());
                        return;
                    }

                    pendingServerEphemeralPub = serverPub;
                    keyAgreed_ = true;
                    rxBuffer.clear();

                    // The key is not yet known to be shared with the server
                    // and nobody in between: nothing goes out under it but
                    // this question, which carries nothing, until the answer
                    // has proved who is on the other end.
                    try {
                        socket->write(secureLayer->sealFrame(MAGIC_SERVER_INFO_REQUEST, 0, QByteArrayLiteral("{}")));
                    } catch (const std::exception& e) {
                        qWarning() << "Could not ask the server who it is:" << e.what();
                        disconnectFromServer();
                    }
                    return;
                }
            }
            return;
        }

        if (keyAgreed_ && !handshakeCompleted) {
            if (rxBuffer.size() > kMaxHandshakeBytes) {
                qWarning() << "Dropping the connection - too much data before the server said who it is";
                rxBuffer.clear();
                disconnectFromServer();
                emit serverUnreachable("The server did not complete the handshake.");
                return;
            }

            SecureRequest req;
            int consumed = 0;
            if (!SecureRequest::deserializeAt(rxBuffer, 0, req, consumed)) {
                if (consumed < 0) {
                    rxBuffer.clear();
                    disconnectFromServer();
                }
                return;
            }

            QByteArray plain;
            try {
                plain = secureLayer->openFrame(req);
            } catch (const std::exception& e) {
                qWarning() << "Dropping the connection - frame rejected:" << e.what();
                rxBuffer.clear();
                disconnectFromServer();
                return;
            }

            rxBuffer.remove(0, consumed);

            // The one frame that may come before the server is trusted is the
            // one that says who it is, and only once.
            if (req.header.magic != MAGIC_SERVER_INFO || !pendingServerIdentityKey.isEmpty()) {
                qWarning() << "Dropping the connection - the server spoke out of turn before it said who it is";
                rxBuffer.clear();
                disconnectFromServer();
                return;
            }

            onServerInfo(plain);
            return;
        }

        if (handshakeCompleted && sessionReady) {
            SecureRequest req;
            int offset = 0;
            int consumed = 0;
            while (SecureRequest::deserializeAt(rxBuffer, offset, req, consumed)) {
                offset += consumed;

                // Every frame after the handshake is sealed, header-bound and
                // sequenced. One that is not is not the server talking, and
                // the connection ends rather than act on it.
                QByteArray plain;
                try {
                    plain = secureLayer->openFrame(req);
                } catch (const std::exception& e) {
                    qWarning() << "Dropping the connection - frame rejected:" << e.what();
                    rxBuffer.clear();
                    disconnectFromServer();
                    return;
                }

                if (req.header.magic == MAGIC_LOGIN_SALT_RESPONSE) {
                    onLoginSalt(plain);
                    continue;
                }

                if (req.header.magic == MAGIC_LOGIN_RESPONSE) {
                    // Only the one answer to a sign-in this connection sent.
                    // Unasked, it could carry a wipe mark or an account for a
                    // connection that never signed in (the one that only shows
                    // the registration form, say) and be acted on all the same.
                    if (!awaitedAnswers_.remove(MAGIC_LOGIN_RESPONSE)) {
                        qWarning() << "Ignoring a sign-in answer to a request this client did not make";
                        continue;
                    }

                    // Answered, whatever it says: nothing more is waited for.
                    setupTimer_->stop();

                    const QJsonObject login = QJsonDocument::fromJson(plain).object();
                    // Read as MessageController reads it, so no status it takes
                    // for a success can pass by the account check below.
                    const bool success = login.value("status").toString().toLower() == QLatin1String("success");

                    // Logins are crowded and this one carried no proof of work: the
                    // salt again, which asks for one, and the same login with it.
                    if (!success && login.value("error").toString() == QLatin1String("POW_REQUIRED")
                        && !pendingCredential_.isEmpty() && powRetries_ < 2) {
                        ++powRetries_;
                        askLoginSalt();
                        continue;
                    }
                    powRetries_ = 0;
                    lastLoginRefusalPasses_ = !success && refusalPasses(login.value("error").toString());

                    // A retry the server refused is this class's to deal with:
                    // the user is in the middle of a session, not at the login form.
                    if (!success && reconnecting_) {
                        onReconnectLoginFailed(login.value("error").toString());
                        return;
                    }

                    // The account this server names for the user has to be
                    // the one it named before; refused, the connection is gone.
                    if (success && !acceptLoginAccount(login)) return;

                    // Logged in with the password, to an account the server
                    // says has no recovery key: issued anew once the DM
                    // identity is up, under the credential just sent.
                    synapsys::crypto::wipeOwned(recoveryCredential_);
                    if (success && pendingByPassword_ && login.value("recoveryUnset").toBool()
                        && !User::fromJsonObject(login.value("user").toObject()).mustChangePassword()) {
                        recoveryCredential_ = pendingCredential_;
                    }

                    // Whether this device erases its copy of the account, now,
                    // before any of it is opened; and the account's code. An
                    // account with no code, logged in to with the password, has
                    // one set up under the credential just sent.
                    if (success) {
                        onLoginApoptosis(login);
                        synapsys::crypto::wipeOwned(firstLoginCode_.credential);
                        firstLoginCode_ = FirstLoginCode();

                        // A retry resumes the session it belongs to, and keeps what that session held.
                        if (!reconnecting_) {
                            synapsys::crypto::wipeOwned(apoptosisCredential_);
                            if (pendingByPassword_ && apoptosisState_.value("state").toString() == QLatin1String("none")
                                && !User::fromJsonObject(login.value("user").toObject()).mustChangePassword())
                                apoptosisCredential_ = pendingCredential_;
                        }
                    }

                    // The salt the session derives its credential with, for
                    // the password checks made later. A remembered login or a
                    // retry never asked for it.
                    const QString salt = login.value("loginSalt").toString();
                    if (success && synapsys::auth::isLoginSalt(salt))
                        pendingLoginSalt_ = salt.toLower();

                    // What this device keeps about logging in to the account: the
                    // cookie it was handed, and whether the account still keeps a
                    // password or code from before protocol 53. Nothing after an
                    // erase by the Apoptosis Code: that device is to look new.
                    if (success) {
                        sessionLegacy_ = login.value("legacyCredential").toBool();
                        const QString username = pendingUsername.isEmpty() ? sessionUsername_ : pendingUsername;
                        auth::LoginHints hints = auth::LoginHints::load(currentServerIdentityKey(), username);
                        hints.modern = !sessionLegacy_;
                        const QString cookie = login.value("knownDevice").toString();
                        if (!cookie.isEmpty()) hints.device = cookie;
                        if (login.value("localPurge").toInt() != 0) auth::LoginHints::forget(currentServerIdentityKey(), username);
                        else hints.save(currentServerIdentityKey(), username);
                        if (!sessionLegacy_) synapsys::crypto::wipeOwned(pendingLegacyCredential_);
                    }

                    // What this connection's device signs to name itself (DEVICE_HELLO),
                    // and the account it signs for. A failed login holds neither.
                    deviceNonce_.clear();
                    helloInFlight_ = false;
                    loggedInUserId_.clear();
                    if (success) {
                        takeDeviceNonce(login);
                        loggedInUserId_ = login.value("user").toObject().value("userId").toString();
                    }

                    // What the next login resumes with. Anything not shaped
                    // like a token is not kept, and the login goes on without.
                    const QString token = login.value("resumeToken").toString();
                    if (success && synapsys::auth::isResumeToken(token)) {
                        synapsys::crypto::wipeOwned(issuedResumeToken_);
                        issuedResumeToken_ = token;
                    }
                }

                // A new account the server names as one this device keeps a
                // vault for, or under another name than asked, is refused.
                // Answers only to what was asked on this connection: a recovery
                // answer unasked would end a live session, a registration one
                // would set up an account nobody made here.
                // A HELLO answer may hand out the nonce a second HELLO signs; every answer,
                // a refusal too, carries the one to sign next.
                if (req.header.magic == MAGIC_DEVICE_HELLO_RESPONSE) {
                    helloInFlight_ = false;
                    takeDeviceNonce(QJsonDocument::fromJson(plain).object());
                }

                if (answersAskedOnly(req.header.magic) && !awaitedAnswers_.remove(req.header.magic)) {
                    qWarning() << "Ignoring an answer to a request this client did not make";
                    continue;
                }

                if (answersAskedOnly(req.header.magic)) setupTimer_->stop();

                if (req.header.magic == MAGIC_REGISTER_RESPONSE && !acceptRegisteredAccount(plain)) return;

                if (req.header.magic == MAGIC_RECOVERY_CHALLENGE) {
                    // Only the one answer to a recovery this client asked for
                    // on this connection. Anything else would have the phrase
                    // derived (slow, if on a worker) and a signature made
                    // over whatever the server chose, for nobody's request.
                    if (!awaitingRecoveryChallenge_ || pendingRecoveryPhrase.isEmpty()) {
                        qWarning() << "Ignoring a recovery challenge nobody asked for";
                        continue;
                    }

                    awaitingRecoveryChallenge_ = false;
                    QJsonDocument doc = QJsonDocument::fromJson(plain);
                    if (doc.isObject() && doc.object().contains("challenge"))
                        answerRecoveryChallenge(doc.object());
                    continue;
                }

                // Two this client says to itself, never the server: a logout
                // (the server ends a session by closing it) and an unreachable
                // server. Coming from it, they would show the login over a live
                // session and clear what it holds.
                if (req.header.magic == MAGIC_LOGOUT || req.header.magic == MAGIC_ERROR_UNREACHABLE) {
                    qWarning() << "Ignoring a frame only this client sends to itself";
                    continue;
                }

                if (!queueFrame(req.header.magic, plain)) {
                    qWarning() << "Dropping the connection - too many frames waiting to be handled";
                    rxBuffer.clear();
                    socket->abort();
                    return;
                }
            }

            if (consumed < 0) {
                qWarning() << "Dropping the connection - frame header declares an impossible body size";
                rxBuffer.clear();
                disconnectFromServer();
                return;
            }

            if (offset > 0) rxBuffer.remove(0, offset);
        }
    });

    connect(socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        // Nobody answered at this endpoint; the next one may.
        if (!reachedServer_ && tryNextEndpoint()) return;

        connectionFailed(socket->errorString());
    });

    connect(socket, &QTcpSocket::disconnected, this, [this]() {
        qDebug() << "Socket disconnected";
        setupTimer_->stop();
        abandonIdentityQuestion();
        deviceNonce_.clear();
        helloInFlight_ = false;
        loggedInUserId_.clear();
        emit connectionEnded();

        // What came before the drop is handled before it, in the order it came:
        // a frame that says why the server is closing is not lost to the
        // teardown that follows. Not from inside a drain already waiting on
        // the user; that one ends with the connection's frames dropped.
        // Its answers are through once that drain is; later, when frames are held or a drain waits.
        if (!draining_) drainPendingFrames();
        if (draining_ || !pendingFrames_.isEmpty()) endedWhileDraining_ = true;
        else emit connectionFramesHandled();
        if (!socket) return;

        if (reconnectArmed_) {
            // Not MAGIC_LOGOUT, which would send the UI back to the login screen.
            scheduleReconnect();
            return;
        }

        messageController->processMessage(
            QApplication::translate("MessageController", "label.logoutMessage").toUtf8(),
            MAGIC_LOGOUT
        );
    });

    qDebug() << "Connecting to server...";
    endpoints_.clear();
    endpointIndex_ = 0;
    reachedServer_ = false;

    // Looked up again every time, so a server that moved is followed.
    const quint64 generation = connectionGeneration_;
    resolver_->resolve(host, port, [this, generation](const QList<Endpoint>& endpoints) {
        if (generation != connectionGeneration_ || !socket) return;

        if (endpoints.isEmpty()) {
            connectionFailed(QStringLiteral("The domain has no SynapSYS service."));
            return;
        }

        endpoints_ = endpoints;
        endpointIndex_ = 0;
        connectToEndpoint();
    });
}

void SocketManager::connectToEndpoint() {
    const Endpoint& endpoint = endpoints_.at(endpointIndex_);

    if (endpointIndex_ + 1 < endpoints_.size()) endpointTimer_->start(kEndpointConnectTimeoutMs);
    socket->connectToHost(endpoint.host, endpoint.port);
}

bool SocketManager::tryNextEndpoint() {
    if (endpointIndex_ + 1 >= endpoints_.size()) return false;

    ++endpointIndex_;
    endpointTimer_->stop();

    // Not from inside the socket's own report of the failure, which is not
    // done with the socket yet.
    const quint64 generation = connectionGeneration_;
    QTimer::singleShot(0, this, [this, generation] {
        if (generation != connectionGeneration_ || !socket || reachedServer_) return;
        connectToEndpoint();
    });
    return true;
}

void SocketManager::connectionFailed(const QString& detail) {
    setupTimer_->stop();
    abandonIdentityQuestion();

    if (reconnectArmed_) {
        qDebug() << "Reconnect attempt failed:" << detail;
        scheduleReconnect();
        return;
    }

    // The server ending the session closes it too; that was said already, and is no unreachable server.
    if (endedByServer_) return;

    // A look at a server nobody asked to reach is not worth a warning when it is away.
    if (quietProbe_) {
        quietProbe_ = false;
        return;
    }

    emit serverUnreachable("Failed to connect. Server is unreachable.");
    messageController->processMessage(
        ("Failed to connect. Server unreachable: " + detail).toUtf8(),
        MAGIC_ERROR_UNREACHABLE
    );
}

void SocketManager::onServerInfo(const QByteArray& plain) {
    const QJsonObject info = QJsonDocument::fromJson(plain).object();
    const QByteArray identityKey = QByteArray::fromBase64(info.value("identityKey").toString().toLatin1());
    const QByteArray signature   = QByteArray::fromBase64(info.value("signature").toString().toLatin1());
    const QString    serverName  = info.value("serverName").toString();
    const QString    iconB64     = info.value("icon").toString();
    const QByteArray iconBytes   = iconB64.isEmpty() ? QByteArray() : QByteArray::fromBase64(iconB64.toLatin1());

    QByteArray iconHash;
    if (!iconBytes.isEmpty()) {
        iconHash.resize(crypto_generichash_BYTES);
        crypto_generichash(
            reinterpret_cast<unsigned char*>(iconHash.data()), iconHash.size(),
            reinterpret_cast<const unsigned char*>(iconBytes.constData()), iconBytes.size(),
            nullptr, 0
        );
    }

    // Our own ephemeral key is in the transcript too, so a relay that
    // swapped it toward the server fails here; and the server's, so this
    // session is the one the identity key vouches for.
    const QByteArray signedMessage = handshakeTranscript(
        clientNonce, secureLayer->getPublicKey(), pendingServerEphemeralPub, serverName.toUtf8(), iconHash,
        kProtocolVersion);
    const bool sigValid = identityKey.size() == crypto_sign_PUBLICKEYBYTES
        && signature.size() == crypto_sign_BYTES
        && crypto_sign_verify_detached(
               reinterpret_cast<const unsigned char*>(signature.constData()),
               reinterpret_cast<const unsigned char*>(signedMessage.constData()), signedMessage.size(),
               reinterpret_cast<const unsigned char*>(identityKey.constData())
           ) == 0;

    if (!sigValid) {
        qWarning() << "Server handshake signature invalid. Aborting.";
        emit serverUnreachable("Server sent an invalid identity signature. Refusing to connect.");
        disconnectFromServer();
        return;
    }

    pendingIconBytes = iconBytes;
    apoptosisArmed_ = info.value("apoptosis").toObject().value("armed").toBool(false);

    // Checked as signed, shown cleaned: one line, nothing invisible, short
    // enough that it cannot pose as the fingerprint or the question around it.
    const QString shownName = synapsys::text::serverName(serverName);
    announcedName_ = shownName;

    if (!trustStore.hasPinnedKey(currentServerId)) {
        pendingServerIdentityKey  = identityKey;
        pendingServerName         = shownName;

        // The user's time, not the server's: nothing is waited for meanwhile.
        setupTimer_->stop();

        // Asked after this read is over: the question waits for the user in
        // a nested loop, and asked from in here the socket would not be read
        // meanwhile, its buffer unchecked, but grow.
        const QString serverId = currentServerId;
        const QString fingerprint = ServerTrustStore::fingerprint(identityKey);
        const quint64 generation = connectionGeneration_;
        QMetaObject::invokeMethod(this, [this, serverId, shownName, fingerprint, generation] {
            if (generation != connectionGeneration_ || pendingServerIdentityKey.isEmpty()) return;
            emit newServerIdentityDiscovered(serverId, shownName, fingerprint);
        }, Qt::QueuedConnection);
        return;
    }

    const QByteArray pinned = trustStore.pinnedKey(currentServerId);
    if (pinned != identityKey) {
        qWarning() << "Server identity key CHANGED for" << currentServerId;
        emit serverIdentityChanged(currentServerId,
            ServerTrustStore::fingerprint(pinned),
            ServerTrustStore::fingerprint(identityKey));
        disconnectFromServer();
        return;
    }

    finishHandshake();
}

void SocketManager::finishHandshake() {
    pendingServerEphemeralPub.clear();
    sessionReady = true;

    // Proved: from here every frame is sealed and counted, and attachments
    // come in large chunks.
    if (socket) socket->setReadBufferSize(0);

    // What it calls itself now, and its picture or none: its owner may have changed either since.
    if (!announcedName_.isEmpty()) emit serverNameUpdated(currentServerId, announcedName_);
    emit serverIconUpdated(currentServerId, QString::fromLatin1(pendingIconBytes.toBase64()));
    pendingIconBytes.clear();
    announcedName_.clear();
    emit serverDetailsUpdated(currentServerId, apoptosisArmed_);

    handshakeCompleted = true;
    rxBuffer.clear();

    // Whether a question went out that the server has to answer.
    bool asked = true;

    switch (pendingAction) {
        case PostHandshakeAction::Login:
            if (pendingUsername.isEmpty()) {
                asked = false;
                break;
            }
            if (!pendingResumeToken_.isEmpty()) {
                // Remembered, or a retry, on a server that hands out tokens:
                // no password and no credential, and nothing to derive.
                awaitedAnswers_.insert(MAGIC_LOGIN_RESPONSE);
                sendSecureRequest(MAGIC_LOGIN_RESUME,
                                  QJsonDocument(QJsonObject{{"token", pendingResumeToken_}}).toJson(QJsonDocument::Compact));
                synapsys::crypto::wipeOwned(pendingResumeToken_);
            } else if (!pendingCredential_.isEmpty() || !pendingPassword_.isEmpty()) {
                // Only now, with the server's identity proved, is there a key to
                // bind the credential to. The salt comes first, with any proof of
                // work the server asks for, even for a credential derived before.
                askLoginSalt();
            } else {
                asked = false;
            }
            break;

        case PostHandshakeAction::Register:
            if (!pendingUsername.isEmpty() && !pendingPassword_.isEmpty())
                sendRegister(pendingUsername, pendingPassword_);
            synapsys::crypto::wipeOwned(pendingPassword_);
            break;

        case PostHandshakeAction::BackupCodeRecovery:
            prepareBackupCodeRecovery();
            break;

        case PostHandshakeAction::SeedPhraseRecovery: {
            awaitingRecoveryChallenge_ = !pendingRecoveryPhrase.isEmpty();
            QJsonObject obj;
            obj["accountId"] = pendingRecoveryAccountId;
            awaitedAnswers_.insert(MAGIC_RECOVERY_RESPONSE);
            sendSecureRequest(MAGIC_RECOVERY_REQUEST,
                QJsonDocument(obj).toJson(QJsonDocument::Compact));
            break;
        }

        case PostHandshakeAction::Probe: {
            // Learned what was wanted: hung up after this read, unless another connection came meanwhile.
            const quint64 generation = connectionGeneration_;
            QMetaObject::invokeMethod(this, [this, generation] {
                if (generation == connectionGeneration_) disconnectFromServer();
            }, Qt::QueuedConnection);
            break;
        }

        case PostHandshakeAction::None:
        default:
            qWarning() << "Handshake OK but no pending action.";
            asked = false;
            break;
    }

    // A connection that only shows a form has nothing to wait for.
    if (!asked) setupTimer_->stop();

    pendingAction = PostHandshakeAction::None;

    // The name and the credential stay until the login is answered: the
    // salt round trip comes first, and the session keeps both for a retry.
}

void SocketManager::askLoginSalt() {
    // The cookie this device was handed for the account, if any: such a device
    // is never asked for a proof of work.
    QJsonObject ask;
    ask["username"] = pendingUsername;
    const auth::LoginHints hints = auth::LoginHints::load(currentServerIdentityKey(), pendingUsername);
    if (!hints.device.isEmpty()) ask["device"] = hints.device;
    sendSecureRequest(MAGIC_LOGIN_SALT, QJsonDocument(ask).toJson(QJsonDocument::Compact));
}

void SocketManager::onLoginSalt(const QByteArray& plain) {
    const QJsonObject answer = QJsonDocument::fromJson(plain).object();
    const QString salt = answer.value("salt").toString().toLower();
    auto fail = [this](const QString& code) {
        synapsys::crypto::wipeOwned(pendingPassword_);
        QJsonObject err;
        err["error"] = code;
        queueFrame(MAGIC_LOGIN_RESPONSE, QJsonDocument(err).toJson(QJsonDocument::Compact));
    };

    if ((pendingPassword_.isEmpty() && pendingCredential_.isEmpty()) || pendingUsername.isEmpty()) { synapsys::crypto::wipeOwned(pendingPassword_); return; }
    if (!synapsys::auth::isLoginSalt(salt)) return fail(answer.value("error").toString(QStringLiteral("SERVER_ERROR")));

    // A proof of work, when the server asks for one; never more than about a second's worth.
    const QJsonObject pow = answer.value("pow").toObject();
    const QByteArray challenge = QByteArray::fromBase64(pow.value("challenge").toString().toLatin1());
    const int bits = pow.value("bits").toInt(0);
    if (!pow.isEmpty() && (challenge.size() != synapsys::auth::kPowChallengeBytes || bits < 1 || bits > synapsys::auth::kMaxPowBits))
        return fail(QStringLiteral("SERVER_ERROR"));

    // Derived on a worker: Argon2id holds a thread for a good part of a
    // second, and this one draws the window and reads the socket. The one from
    // before protocol 53 as well, until this account was last seen without it.
    const QByteArray identity = currentServerIdentityKey();
    const quint64 generation = connectionGeneration_;
    const auth::LoginHints hints = auth::LoginHints::load(identity, pendingUsername);
    const bool typed = !pendingPassword_.isEmpty();
    auto secret = std::make_shared<QString>(pendingPassword_.constData(), pendingPassword_.size());
    synapsys::crypto::wipeOwned(pendingPassword_);

    struct Derived {
        QString credential;  ///< Empty: the one derived before is sent again.
        QString legacy;
        QByteArray nonce;
    };
    auto* watcher = new QFutureWatcher<Derived>(this);
    connect(watcher, &QFutureWatcher<Derived>::finished, this, [this, watcher, generation, typed] {
        // Taken, not copied: wiping it then wipes the only copy.
        Derived derived = watcher->future().takeResult();
        watcher->deleteLater();

        // The connection it was made for has gone: nothing is sent on another.
        if (generation != connectionGeneration_ || !isConnected() || !sessionReady || pendingUsername.isEmpty()) {
            synapsys::crypto::wipeOwned(derived.credential);
            synapsys::crypto::wipeOwned(derived.legacy);
            return;
        }
        if (typed) {
            synapsys::crypto::wipeOwned(pendingCredential_);
            synapsys::crypto::wipeOwned(pendingLegacyCredential_);
            pendingCredential_ = derived.credential;
            pendingLegacyCredential_ = derived.legacy;
            synapsys::crypto::wipeOwned(derived.credential);
            synapsys::crypto::wipeOwned(derived.legacy);
        }
        if (pendingCredential_.isEmpty()) {
            QJsonObject err;
            err["error"] = QStringLiteral("SERVER_ERROR");
            queueFrame(MAGIC_LOGIN_RESPONSE, QJsonDocument(err).toJson(QJsonDocument::Compact));
            return;
        }

        QJsonObject login;
        login["username"] = pendingUsername;
        login["password"] = pendingCredential_;
        if (!pendingLegacyCredential_.isEmpty()) login["legacy"] = pendingLegacyCredential_;
        // A token to log back in with, instead of keeping the credential for it.
        login["resume"] = true;
        const auth::LoginHints hints = auth::LoginHints::load(currentServerIdentityKey(), pendingUsername);
        if (!hints.device.isEmpty()) login["device"] = hints.device;
        if (!derived.nonce.isEmpty()) login["pow"] = QString::fromLatin1(derived.nonce.toBase64());

        // A new account's code, chosen before it could sign in, goes with its first login.
        if (!firstLoginCode_.credential.isEmpty() && firstLoginCode_.server == currentServerIdentityKey()
            && firstLoginCode_.username == pendingUsername.trimmed().toCaseFolded()) {
            login["apoptosis"] = firstLoginCode_.credential;
            login["apoptosisOwn"] = firstLoginCode_.own;
        }
        // A retry after a proof of work is still the login the password was typed for.
        pendingByPassword_ = pendingByPassword_ || typed;
        awaitedAnswers_.insert(MAGIC_LOGIN_RESPONSE);
        sendSecureRequest(MAGIC_LOGIN, QJsonDocument(login).toJson(QJsonDocument::Compact));
    });
    watcher->setFuture(QtConcurrent::run([secret, salt, identity, legacy = !hints.modern, challenge, bits] {
        Derived out;
        if (!secret->isEmpty()) {
            try {
                out.credential = synapsys::auth::loginCredential(*secret, salt, identity);
                if (legacy) out.legacy = synapsys::auth::legacyLoginCredential(*secret, salt, identity);
            } catch (const std::exception& e) {
                qWarning() << "The login credential could not be derived:" << e.what();
                synapsys::crypto::wipeOwned(out.credential);
                synapsys::crypto::wipeOwned(out.legacy);
            }
        }
        synapsys::crypto::wipeOwned(*secret);
        if (bits > 0) out.nonce = synapsys::auth::solvePow(challenge, bits);
        return out;
    }));
}

void SocketManager::prepareBackupCodeRecovery() {
    // Taken from the members, so they are held nowhere once the worker is done.
    const QString accountId = pendingBackupAccountId;
    auto code = std::make_shared<QString>(pendingBackupCode.constData(), pendingBackupCode.size());
    auto newPassword = std::make_shared<QString>(pendingBackupNewPassword.constData(), pendingBackupNewPassword.size());
    pendingBackupAccountId.clear();
    synapsys::crypto::wipeOwned(pendingBackupCode);
    synapsys::crypto::wipeOwned(pendingBackupNewPassword);

    struct Prepared {
        QString verifier, newSalt, newCredential;
        bool notACode = false;
        bool ok = false;
    };

    // On a worker: the verifier and the credential are Argon2id derivations.
    const QByteArray identity = currentServerIdentityKey();
    const quint64 generation = connectionGeneration_;
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [this, watcher, generation, accountId] {
        Prepared p = watcher->future().takeResult();
        watcher->deleteLater();

        if (generation != connectionGeneration_ || !isConnected() || !sessionReady) {
            synapsys::crypto::wipeOwned(p.newCredential);
            return;
        }

        // Not a code at all: refused here, as the server would refuse it.
        if (p.notACode) {
            queueFrame(MAGIC_BACKUP_RECOVERY_RESPONSE, QByteArrayLiteral("{\"error\":\"INVALID_CODE\"}"));
            return;
        }
        if (!p.ok) {
            queueFrame(MAGIC_BACKUP_RECOVERY_RESPONSE, QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"));
            return;
        }

        // The code stays here; the server is sent its verifier.
        QJsonObject obj;
        obj["accountId"]   = accountId;
        obj["verifier"]    = p.verifier;
        obj["newPassword"] = p.newCredential;
        obj["newSalt"]     = p.newSalt;
        awaitedAnswers_.insert(MAGIC_BACKUP_RECOVERY_RESPONSE);
        sendSecureRequest(MAGIC_BACKUP_RECOVERY, QJsonDocument(obj).toJson(QJsonDocument::Compact));
        synapsys::crypto::wipeOwned(p.newCredential);
    });
    watcher->setFuture(QtConcurrent::run([code, newPassword, identity] {
        Prepared p;
        try {
            p.verifier = synapsys::auth::backupCodeVerifier(*code);
            if (p.verifier.isEmpty()) {
                p.notACode = true;
            } else {
                p.newSalt = synapsys::auth::newLoginSalt();
                p.newCredential = synapsys::auth::loginCredential(*newPassword, p.newSalt, identity);
                p.ok = true;
            }
        } catch (const std::exception& e) {
            qWarning() << "Backup-code recovery could not be prepared:" << e.what();
            synapsys::crypto::wipeOwned(p.newCredential);
        }
        synapsys::crypto::wipeOwned(*code);
        synapsys::crypto::wipeOwned(*newPassword);
        return p;
    }));
}

void SocketManager::answerRecoveryChallenge(const QJsonObject& challengeObj) {
    const QByteArray challenge = QByteArray::fromHex(challengeObj["challenge"].toString().toLatin1());
    const QByteArray salt = QByteArray::fromHex(challengeObj["salt"].toString().toLatin1());

    // Taken from the members, so they are held nowhere once the worker is done.
    auto phrase = std::make_shared<QStringList>(pendingRecoveryPhrase);
    auto newPassword = std::make_shared<QString>(pendingRecoveryNewPassword.constData(), pendingRecoveryNewPassword.size());
    const QString accountId = pendingRecoveryAccountId;
    pendingRecoveryPhrase.clear();
    synapsys::crypto::wipeOwned(pendingRecoveryNewPassword);
    pendingRecoveryAccountId.clear();

    struct Signed {
        QByteArray signature;
        QString newSalt, newCredential;
        bool ok = false;
    };

    // Derived on a worker, from the phrase and the salt the server holds for
    // this account, and discarded straight after (Argon2id, twice). What is
    // signed names this server, the account and the credential being set,
    // under a domain of its own.
    const QByteArray identity = currentServerIdentityKey();
    const quint64 generation = connectionGeneration_;
    auto* watcher = new QFutureWatcher<Signed>(this);
    connect(watcher, &QFutureWatcher<Signed>::finished, this, [this, watcher, generation, accountId] {
        Signed done = watcher->future().takeResult();
        watcher->deleteLater();

        if (generation != connectionGeneration_ || !isConnected() || !sessionReady) {
            synapsys::crypto::wipeOwned(done.newCredential);
            return;
        }
        if (!done.ok) {
            QJsonObject err;
            err["error"] = QStringLiteral("SERVER_ERROR");
            queueFrame(MAGIC_RECOVERY_RESPONSE, QJsonDocument(err).toJson(QJsonDocument::Compact));
            return;
        }

        QJsonObject verify;
        verify["accountId"]   = accountId;
        verify["signature"]   = QString::fromLatin1(done.signature.toHex());
        verify["newPassword"] = done.newCredential;
        verify["newSalt"]     = done.newSalt;
        awaitedAnswers_.insert(MAGIC_RECOVERY_RESPONSE);
        sendSecureRequest(MAGIC_RECOVERY_VERIFY, QJsonDocument(verify).toJson(QJsonDocument::Compact));
        synapsys::crypto::wipeOwned(done.newCredential);
    });
    watcher->setFuture(QtConcurrent::run([phrase, newPassword, accountId, challenge, salt, identity] {
        Signed out;
        try {
            out.newSalt = synapsys::auth::newLoginSalt();
            out.newCredential = synapsys::auth::loginCredential(*newPassword, out.newSalt, identity);
            QByteArray pubKey, privKey;
            deriveKeypairFromMnemonic(*phrase, salt, pubKey, privKey);
            out.signature = signChallenge(synapsys::auth::recoveryMessage(identity, accountId, challenge,
                                                                          out.newSalt, out.newCredential),
                                          privKey);
            sodium_memzero(privKey.data(), static_cast<size_t>(privKey.size()));
            out.ok = true;
        } catch (const std::exception& e) {
            qWarning() << "Challenge signing failed:" << e.what();
            synapsys::crypto::wipeOwned(out.newCredential);
        }
        synapsys::crypto::wipeOwned(*newPassword);
        synapsys::crypto::wipeOwned(*phrase);
        return out;
    }));
}

void SocketManager::sendCodeSet(quint32 magic, quint32 answer, const QStringList& codes, const QJsonArray& verifiers,
                                const CodeWraps::Made& wraps, const QString& currentHash, QString& legacy, QJsonObject request) {
    wipePendingBackupCodes();
    pendingBackupCodes_ = codes;
    pendingSetId_ = setIdFor(verifiers);
    pendingCodesWrapped_ = wraps.ok;

    request["current"] = currentHash;
    if (!legacy.isEmpty()) request["currentLegacy"] = legacy;
    synapsys::crypto::wipeOwned(legacy);
    request["verifiers"] = verifiers;
    if (wraps.ok) {
        request["wraps"] = wraps.wraps;
        request["keyring"] = wraps.keyring;
    }
    awaitedAnswers_.insert(answer);
    sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

void SocketManager::wipePendingBackupCodes() {
    synapsys::crypto::wipeOwned(pendingBackupCodes_);

    // The recovery phrase is made and shown with the codes, and goes with them.
    synapsys::crypto::wipeOwned(pendingMnemonic);
}

void SocketManager::wipePendingSecrets() {
    synapsys::crypto::wipeOwned(loginCredential_);
    synapsys::crypto::wipeOwned(pendingPassword_);
    synapsys::crypto::wipeOwned(pendingCredential_);
    synapsys::crypto::wipeOwned(pendingResumeToken_);
    synapsys::crypto::wipeOwned(issuedResumeToken_);
    synapsys::crypto::wipeOwned(pendingNewCredential_);
    synapsys::crypto::wipeOwned(pendingBackupCode);
    synapsys::crypto::wipeOwned(pendingBackupNewPassword);
    synapsys::crypto::wipeOwned(pendingRecoveryNewPassword);
    synapsys::crypto::wipeOwned(recoveryCredential_);
    synapsys::crypto::wipeOwned(pendingRecoveryPhrase);
    wipePendingBackupCodes();
}

bool SocketManager::acceptLoginAccount(const QJsonObject& login) {
    const QJsonObject user = login.value("user").toObject();
    const QString accountId = user.value("accountId").toString();
    const QString userId = user.value("userId").toString();
    const QString username = user.value("username").toString();

    // An account this check cannot compare is not logged in to: a user id
    // left out, or sent as a number, would skip it, and a fresh vault and DM
    // identity would follow without a word. So would an account id in
    // another letter case, which names other files on a case-sensitive disk.
    if (!LocalVault::isAccountId(accountId) || !LocalVault::isPeerId(userId) || username.trimmed().isEmpty())
        return refuseLoginAccount(QStringLiteral("BAD_ACCOUNT_ID"));

    const QString tag = LocalVault::serverTag(currentServerIdentityKey());
    const KnownAccounts::Verdict verdict = KnownAccounts::check(tag, userId, username, accountId);

    // An account never seen here is the one the user asked for, by name: a
    // look-alike name, with ids of its own, is another account, and so is
    // anything once the name typed and the name answered differ.
    const bool asked = pendingUsername.isEmpty()
        || KnownAccounts::sameName(username, pendingUsername);
    if (verdict == KnownAccounts::Verdict::Same || (verdict == KnownAccounts::Verdict::New && asked)) {
        KnownAccounts::remember(tag, userId, username, accountId);
        return true;
    }

    // The server says this user is another account than it said before.
    // Going on would open a fresh vault under the new id, with a new DM
    // identity and no verified contacts, and take whatever keys it hands
    // out for them on trust. Refused, and said why.
    qWarning() << "The server names another account for this user than it did before; not logging in.";
    return refuseLoginAccount(QStringLiteral("ACCOUNT_CHANGED"));
}

bool SocketManager::acceptRegisteredAccount(const QByteArray& plain) {
    const QJsonObject answer = QJsonDocument::fromJson(plain).object();
    const QString status = answer.value("status").toString().toLower();
    if (status != QLatin1String("success") && status != QLatin1String("register_ok")) return true;

    const QJsonObject user = answer.value("user").toObject();
    const QString accountId = answer.value("accountId").toString();
    const QString userId = user.value("userId").toString();
    const QString username = user.value("username").toString();

    auto refuse = [this](const QString& code) {
        disconnectFromServer();
        QJsonObject refusal;
        refusal["status"] = QStringLiteral("error");
        refusal["error"] = code;
        queueFrame(MAGIC_REGISTER_RESPONSE, QJsonDocument(refusal).toJson(QJsonDocument::Compact));
        return false;
    };

    if (!LocalVault::isAccountId(accountId) || !LocalVault::isPeerId(userId) || username.trimmed().isEmpty())
        return refuse(QStringLiteral("BAD_ACCOUNT_ID"));

    // A new account is new: an id this device keeps a vault or a record for
    // would have that account's vault set aside and a fresh one made under
    // this password. Nor is it another name than the one asked for.
    const QString tag = LocalVault::serverTag(currentServerIdentityKey());
    if (LocalVault::exists(accountId)
        || KnownAccounts::check(tag, userId, username, accountId) != KnownAccounts::Verdict::New
        || (!pendingUsername.isEmpty() && !KnownAccounts::sameName(username, pendingUsername))) {
        qWarning() << "The server names an account this device knows for a new registration; not going on.";
        return refuse(QStringLiteral("ACCOUNT_CHANGED"));
    }

    KnownAccounts::remember(tag, userId, username, accountId);
    return true;
}

bool SocketManager::refuseLoginAccount(const QString& code) {
    lastLoginRefusalPasses_ = false;
    if (reconnecting_) onReconnectLoginFailed(code);
    else disconnectFromServer();

    QJsonObject refusal;
    refusal["status"] = QStringLiteral("error");
    refusal["error"] = code;
    queueFrame(MAGIC_LOGIN_RESPONSE, QJsonDocument(refusal).toJson(QJsonDocument::Compact));
    return false;
}

void SocketManager::onLoginApoptosis(const QJsonObject& login) {
    apoptosisState_ = login.value("apoptosis").toObject();

    // Only a sign-in typed on this device can have been made with the code:
    // on a resumed one these would be a server's word for something that
    // cannot have happened, and they erase, so they are not taken.
    const bool typed = pendingByPassword_;
    accountErased_ = typed && login.value("erased").toInt() == 1;

    const QJsonObject user = login.value("user").toObject();
    const QString accountId = user.value("accountId").toString();
    const quint64 userId = user.value("userId").toString().toULongLong();
    const QString serverTag = LocalVault::serverTag(currentServerIdentityKey());
    const QString mark = login.value("wipeMark").toString();

    // The mark changes each time the account is erased: one that is not the
    // one this device last saw means it was, from somewhere else. Kept per
    // account and server, and random, so it tells nobody anything.
    static const QRegularExpression markShape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    const bool shaped = markShape.match(mark).hasMatch();
    const QString key = QStringLiteral("apoptosis/marks/%1/%2").arg(serverTag, accountId);
    QSettings settings;
    const QString seen = settings.value(key).toString();
    const bool markChanged = shaped && !seen.isEmpty() && seen != mark;

    // Only on a sign-in typed here, whose password the server had to check:
    // a resumed one, or a retry, never erases on the server's word.
    const bool erase = typed && ((login.value("localPurge").toInt() == 1) || markChanged);

    // Not in the middle of a session, whose stores are open: a retry
    // resumes a chain, and erasing the account ends every one.
    bool erased = !erase;
    if (erase && !reconnecting_ && LocalVault::isAccountId(accountId) && userId != 0) {
        emit accountErasureDue(accountId, userId, serverTag, user.value("username").toString());

        // Erased there and then (a direct connection): an erase cut short is
        // not marked as seen, so the next sign-in tries it again.
        erased = !LocalVault::holdsAnythingFor(accountId);
    }

    // A changed mark is kept only once the erase it asks for has been done;
    // otherwise the next typed sign-in would see it as the one already seen.
    const bool mayRecord = markChanged ? (erase && erased) : erased;
    if (shaped && mayRecord && LocalVault::isAccountId(accountId)) settings.setValue(key, mark);

    emit apoptosisStateChanged(apoptosisState_);
}

void SocketManager::holdApoptosisCredential(const QString& credential) {
    synapsys::crypto::wipeOwned(apoptosisCredential_);
    apoptosisCredential_ = credential;
}

void SocketManager::holdFirstLoginCode(const QString& code, bool own) {
    synapsys::crypto::wipeOwned(firstLoginCode_.credential);
    firstLoginCode_ = FirstLoginCode();
    if (!synapsys::auth::isLoginSalt(registeredSalt_) || registeredUsername_.isEmpty() || code.isEmpty()) return;

    // Derived on a worker, as every credential is; what is kept is only that.
    FirstLoginCode pending;
    pending.server = currentServerIdentityKey();
    pending.username = registeredUsername_.trimmed().toCaseFolded();
    pending.own = own;
    const QString salt = registeredSalt_;
    const QByteArray identity = pending.server;
    auto secret = std::make_shared<QString>(code.constData(), code.size());

    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, pending]() mutable {
        pending.credential = watcher->future().takeResult();
        watcher->deleteLater();
        synapsys::crypto::wipeOwned(firstLoginCode_.credential);
        firstLoginCode_ = pending;
        synapsys::crypto::wipeOwned(pending.credential);
    });
    watcher->setFuture(QtConcurrent::run([secret, salt, identity] {
        QString credential;
        try {
            credential = synapsys::auth::loginCredential(*secret, salt, identity);
        } catch (const std::exception& e) {
            qWarning() << "The code's credential could not be derived:" << e.what();
        }
        synapsys::crypto::wipeOwned(*secret);
        return credential;
    }));

    // Kept for this one account's first sign-in, and nothing else.
    registeredSalt_.clear();
    registeredUsername_.clear();
}

void SocketManager::sendApoptosisSet(const QString& password, const QString& code, bool own) {
    if (!isConnected() || !sessionReady) {
        emit apoptosisAnswered(false, messageController->getErrorMessage(QStringLiteral("NOT_CONNECTED")));
        return;
    }

    // The password typed, or the credential of the login or new password that is held for this.
    const bool typed = !password.isEmpty();
    const QStringList secrets = typed ? QStringList{ code, password } : QStringList{ code };
    credentialsFor(secrets, this, [this, typed, own](const QStringList& credentials) {
        const QString current = typed ? credentials.value(1) : apoptosisCredential_;
        if (credentials.value(0).isEmpty() || current.isEmpty() || !isConnected()) {
            emit apoptosisAnswered(false, messageController->getErrorMessage(QStringLiteral("SERVER_ERROR")));
            return;
        }

        QJsonObject obj;
        obj["current"] = current;
        withLegacy(obj, QStringLiteral("current"), current);
        obj["code"]    = credentials.value(0);
        obj["own"]     = own;
        awaitedAnswers_.insert(MAGIC_APOPTOSIS_SET_RESPONSE);
        sendSecureRequest(MAGIC_APOPTOSIS_SET, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    });
}

void SocketManager::sendApoptosisRemove(const QString& password) {
    if (!isConnected() || !sessionReady) {
        emit apoptosisAnswered(false, messageController->getErrorMessage(QStringLiteral("NOT_CONNECTED")));
        return;
    }

    credentialsFor({ password }, this, [this](const QStringList& credentials) {
        if (credentials.value(0).isEmpty() || !isConnected()) {
            emit apoptosisAnswered(false, messageController->getErrorMessage(QStringLiteral("SERVER_ERROR")));
            return;
        }

        QJsonObject obj{ {"current", credentials.value(0)} };
        withLegacy(obj, QStringLiteral("current"), credentials.value(0));
        awaitedAnswers_.insert(MAGIC_APOPTOSIS_REMOVE_RESPONSE);
        sendSecureRequest(MAGIC_APOPTOSIS_REMOVE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    });
}

bool SocketManager::provisionRecoveryIfDue() {
    if (recoveryCredential_.isEmpty()) return false;

    // Taken, so it is asked for once and not held after.
    QString credential = recoveryCredential_;
    recoveryCredential_.clear();
    const bool sent = isConnected() && sessionReady;
    if (sent) sendRecoveryProvision(credential);
    synapsys::crypto::wipeOwned(credential);
    return sent;
}

void SocketManager::sendLogout() {
    if (!isConnected() || !sessionReady) return;

    // Ends the session's chain of resume tokens on the server, which closes
    // the connection without an answer.
    secureLayer->sendSecure(static_cast<SocketType>(socket->socketDescriptor()), MAGIC_LOGOUT, 0, QJsonObject());
}

QString SocketManager::credentialFor(const QString& password) const {
    if (!synapsys::auth::isLoginSalt(sessionLoginSalt_)) return {};
    try {
        return synapsys::auth::loginCredential(password, sessionLoginSalt_, currentServerIdentityKey());
    } catch (const std::exception& e) {
        qWarning() << "The login credential could not be derived:" << e.what();
        return {};
    }
}

void SocketManager::credentialsFor(const QStringList& passwords, QObject* context,
                                   std::function<void(QStringList)> done) const
{
    // On a worker: each is an Argon2id derivation. The answer goes to
    // @p context's thread, and not at all once it is gone.
    const QString salt = sessionLoginSalt_;
    const QByteArray identity = currentServerIdentityKey();
    // While the account keeps a password or code from before protocol 53, the
    // old credential of each goes out beside it; see withLegacy().
    const bool legacy = sessionLegacy_;
    auto secrets = std::make_shared<QStringList>();
    for (const QString& password : passwords) secrets->append(QString(password.constData(), password.size()));

    // Each credential, then its old one when asked for.
    auto* watcher = new QFutureWatcher<QStringList>(context);
    QObject::connect(watcher, &QFutureWatcher<QStringList>::finished, context, [this, watcher, legacy, done = std::move(done)] {
        QStringList both = watcher->future().takeResult();
        watcher->deleteLater();
        QStringList credentials;
        for (int i = 0; i < both.size(); i += 2) {
            credentials.append(both[i]);
            if (legacy && !both[i].isEmpty() && !both.value(i + 1).isEmpty()) legacyFor_.insert(both[i], both[i + 1]);
        }
        for (QString& credential : both) synapsys::crypto::wipeOwned(credential);
        done(credentials);
        // The table first: its keys share the credentials' text, which is only
        // zeroed in place once nothing else holds it.
        for (QString& old : legacyFor_) synapsys::crypto::wipeOwned(old);
        legacyFor_.clear();
        for (QString& credential : credentials) synapsys::crypto::wipeOwned(credential);
    });
    watcher->setFuture(QtConcurrent::run([secrets, salt, identity, legacy] {
        QStringList out;
        for (QString& secret : *secrets) {
            QString credential, old;
            if (synapsys::auth::isLoginSalt(salt)) {
                try {
                    credential = synapsys::auth::loginCredential(secret, salt, identity);
                    if (legacy) old = synapsys::auth::legacyLoginCredential(secret, salt, identity);
                } catch (const std::exception& e) {
                    qWarning() << "The login credential could not be derived:" << e.what();
                }
            }
            out.append(credential);
            out.append(old);
            synapsys::crypto::wipeOwned(secret);
        }
        return out;
    }));
}

void SocketManager::withLegacy(QJsonObject& request, const QString& field, const QString& credential) {
    const QString old = legacyFor_.value(credential);
    if (!old.isEmpty()) request[field + QStringLiteral("Legacy")] = old;
}

void SocketManager::onLoginSucceeded() {
    if (!pendingUsername.isEmpty()) sessionUsername_ = pendingUsername;

    if (!pendingCredential_.isEmpty()) {
        // Kept apart for a recovery on this device remaking the codes; dropped once linked otherwise.
        synapsys::crypto::wipeOwned(loginCredential_);
        loginCredential_ = QString(pendingCredential_.constData(), pendingCredential_.size());

        synapsys::crypto::wipeOwned(sessionPasswordHash_);
        synapsys::crypto::wipeOwned(sessionLegacyCredential_);
        sessionPasswordHash_ = pendingCredential_;
        sessionLegacyCredential_ = pendingLegacyCredential_;
        pendingCredential_.clear();
        pendingLegacyCredential_.clear();
    }

    // A retry resumes with the token the login handed out, so the credential,
    // a password equivalent, is not held for it.
    if (!issuedResumeToken_.isEmpty()) {
        synapsys::crypto::wipeOwned(sessionResumeToken_);
        sessionResumeToken_ = issuedResumeToken_;
        issuedResumeToken_.clear();
        synapsys::crypto::wipeOwned(sessionPasswordHash_);
        synapsys::crypto::wipeOwned(sessionLegacyCredential_);
    }

    if (!pendingLoginSalt_.isEmpty()) sessionLoginSalt_ = pendingLoginSalt_;
    pendingLoginSalt_.clear();
    pendingUsername.clear();

    // Only now. Arming any earlier would retry a connection that never got a
    // session, which is a failure to log in and belongs in front of the user.
    loggedIn_ = true;
    reconnectArmed_   = true;
    reconnectAttempt_ = 0;
    if (reconnectTimer_) reconnectTimer_->stop();

    if (reconnecting_) {
        reconnecting_ = false;
        emit reconnected();
    }
}

void SocketManager::scheduleReconnect() {
    if (!reconnectArmed_) return;

    // One drop, one step. A lost connection raises both errorOccurred and
    // disconnected, which would otherwise consume two steps of the backoff.
    if (reconnectTimer_ && reconnectTimer_->isActive()) return;

    if (reconnectAttempt_ >= kMaxReconnectAttempts) {
        qWarning() << "Giving up reconnecting after" << reconnectAttempt_ << "attempts";
        disarmReconnect();
        messageController->processMessage(
            QApplication::translate("MessageController", "label.logoutMessage").toUtf8(),
            MAGIC_LOGOUT
        );
        emit reconnectAbandoned();
        return;
    }

    reconnecting_ = true;
    ++reconnectAttempt_;

    int delayMs = kBaseReconnectMs;
    for (int i = 1; i < reconnectAttempt_ && delayMs < kMaxReconnectMs; ++i)
        delayMs *= 2;
    delayMs = qMin(delayMs, kMaxReconnectMs);

    // Jitter, because every client of a server that just restarted would
    // otherwise come back at the same instant and knock it over again.
    const int spread = delayMs / 5;
    delayMs += static_cast<int>(randombytes_uniform(static_cast<uint32_t>(2 * spread + 1))) - spread;

    if (!reconnectTimer_) {
        reconnectTimer_ = new QTimer(this);
        reconnectTimer_->setSingleShot(true);
        connect(reconnectTimer_, &QTimer::timeout, this, &SocketManager::attemptReconnect);
    }

    qDebug() << "Reconnecting in" << delayMs << "ms, attempt"
             << reconnectAttempt_ << "of" << kMaxReconnectAttempts;
    emit reconnecting(reconnectAttempt_, kMaxReconnectAttempts, (delayMs + 999) / 1000);
    reconnectTimer_->start(delayMs);
}

void SocketManager::attemptReconnect() {
    if (!reconnectArmed_) return;
    beginConnection(currentServerId, currentHost, currentPort,
                    PostHandshakeAction::Login,
                    sessionUsername_, QString(), sessionPasswordHash_, QString(), sessionResumeToken_);
    if (!sessionPasswordHash_.isEmpty()) pendingLegacyCredential_ = sessionLegacyCredential_;
}

bool SocketManager::refusalPasses(const QString& error) {
    // A busy server, an address that waits, an old connection still counted
    // among the account's sessions, or logins so crowded a proof of work did not do.
    return error == QLatin1String("SERVER_BUSY") || error == QLatin1String("TOO_MANY_ATTEMPTS")
        || error == QLatin1String("TOO_MANY_SESSIONS") || error == QLatin1String("POW_REQUIRED");
}

void SocketManager::onReconnectLoginFailed(const QString& error) {
    if (refusalPasses(error)) {
        rxBuffer.clear();
        socket->abort();
        return;
    }

    // Anything else: the session cannot be had back without the password.
    disarmReconnect();
    teardownSocket();
    messageController->processMessage(
        QApplication::translate("MessageController", "label.logoutMessage").toUtf8(),
        MAGIC_LOGOUT
    );
    emit reconnectRefused();
}

void SocketManager::disarmReconnect() {
    reconnectArmed_   = false;
    reconnecting_     = false;
    reconnectAttempt_ = 0;
    if (reconnectTimer_) reconnectTimer_->stop();

    // Wiped rather than cleared: the credential is password-equivalent on
    // this server, and clear() leaves the old buffer readable.
    synapsys::crypto::wipeOwned(sessionPasswordHash_);
    synapsys::crypto::wipeOwned(sessionResumeToken_);
    sessionUsername_.clear();
    sessionLoginSalt_.clear();

    // What the session held for its account's code: a retry keeps it, the end of the session does not.
    synapsys::crypto::wipeOwned(apoptosisCredential_);
    apoptosisState_ = QJsonObject();
    accountErased_ = false;
    wipePendingSecrets();
}

bool SocketManager::confirmNewServerIdentity(const QString& serverId, bool trust) {
    // A late answer: the connection that asked is gone, or it was about
    // another server. It must not end the connection that is up now.
    if (pendingServerIdentityKey.isEmpty() || serverId != currentServerId) return false;

    if (!trust || !isConnected()) {
        disconnectFromServer();
        pendingServerEphemeralPub.clear();
        pendingServerIdentityKey.clear();
        pendingServerName.clear();
        return false;
    }

    trustStore.trust(currentServerId, pendingServerIdentityKey);
    pendingServerIdentityKey.clear();
    pendingServerName.clear();
    setupTimer_->start();
    finishHandshake();
    return true;
}

bool SocketManager::answersAskedOnly(quint32 magic) {
    return magic == MAGIC_REGISTER_RESPONSE || magic == MAGIC_RECOVERY_RESPONSE
        || magic == MAGIC_BACKUP_RECOVERY_RESPONSE || magic == MAGIC_BACKUP_REGENERATE_RESPONSE
        || magic == MAGIC_RECOVERY_PROVISION_RESPONSE || magic == MAGIC_APOPTOSIS_SET_RESPONSE
        || magic == MAGIC_APOPTOSIS_REMOVE_RESPONSE || magic == MAGIC_BACKUP_CODE_OPEN_RESPONSE
        || magic == MAGIC_CODE_WRAPS_SET_RESPONSE || magic == MAGIC_KEYRING_SET_RESPONSE;
}

void SocketManager::endBeforeSession(const QString& why, bool permanent) {
    // Retrying a session that dropped: a server that is full, restarting or
    // mid-upgrade is tried again later, as a dropped connection is. Ended
    // for good, the session's token would be forgotten over a busy moment.
    if (reconnectArmed_ && socket && !permanent) {
        rxBuffer.clear();
        socket->abort();
        return;
    }

    // What no retry changes (a server now speaking another protocol) ends a
    // session being retried as well: back to the login, and said why.
    const bool wasSession = reconnectArmed_;
    rxBuffer.clear();
    disconnectFromServer();
    if (wasSession)
        messageController->processMessage(
            QApplication::translate("MessageController", "label.logoutMessage").toUtf8(), MAGIC_LOGOUT);
    if (!why.isEmpty()) emit serverUnreachable(why);
}

void SocketManager::onSetupSilent() {
    if (!socket || loggedIn_) return;

    // Connected, and then nothing for too long: the same as a server that
    // cannot be reached, and a reconnect tries again.
    qWarning() << "The server stopped answering before the sign-in was through";
    teardownSocket();
    connectionFailed(QStringLiteral("The server is not answering."));
}

void SocketManager::abandonIdentityQuestion() {
    if (pendingServerIdentityKey.isEmpty()) return;

    pendingServerEphemeralPub.clear();
    pendingServerIdentityKey.clear();
    pendingServerName.clear();
    emit serverIdentityQuestionWithdrawn(currentServerId);
}

void SocketManager::disconnectFromServer() {
    disarmReconnect();
    teardownSocket();
}

void SocketManager::teardownSocket() {
    loggedIn_ = false;
    deviceNonce_.clear();
    helloInFlight_ = false;
    loggedInUserId_.clear();

    // A lookup or a move to the next endpoint still under way is for a
    // connection that is over.
    if (resolver_) resolver_->cancel();
    if (endpointTimer_) endpointTimer_->stop();
    if (setupTimer_) setupTimer_->stop();
    endpoints_.clear();
    endpointIndex_ = 0;
    reachedServer_ = false;

    // Whatever was waiting on this connection will not be answered on it.
    wipePendingSecrets();
    abandonIdentityQuestion();
    awaitingRecoveryChallenge_ = false;

    // Whatever the old connection sent and nobody has handled yet is its own,
    // and is not handed on once it has ended.
    ++connectionGeneration_;
    pendingFrames_.clear();
    pendingFrameBytes_ = 0;
    framesHeld_ = false;
    awaitedAnswers_.clear();
    resetMailboxAck();

    if (socket) {
        emit connectionEnded();
        endedWhileDraining_ = false;
        emit connectionFramesHandled();
        // Disconnected first, or closing the socket re-enters the handler that
        // decides whether to retry - and reports a drop we asked for.
        socket->disconnect(this);
        socket->disconnectFromHost();
        socket->close();
        socket->deleteLater();
        socket = nullptr;
    }

    rxBuffer.clear();
}

void SocketManager::sendSecureRequest(quint32 magic, const QByteArray& plainBody, quint8 /*layerFlags*/) {
    if (!isConnected()) {
        // The one place a refused send is reported. Every caller used to check
        // as well, so the user saw the same failure twice.
        qWarning().nospace()
            << "Refusing to send magic 0x" << Qt::hex << magic << Qt::dec
            << ": socket is " << (socket ? "not connected" : "gone");
        messageController->processMessage("ERROR: Not connected to the server", MAGIC_ERROR);
        return;
    }

    if (!sessionReady) {
        qWarning() << "sendSecureRequest called before session key is ready";
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(plainBody);
    if (!doc.isObject()) {
        qWarning() << "Invalid JSON payload";
        return;
    }

    secureLayer->sendSecure(static_cast<SocketType>(socket->socketDescriptor()), magic, 0, doc.object());
}

bool SocketManager::sendRequest(quint32 magic, const QJsonObject& body) {
    if (!isConnected() || !sessionReady) return false;
    return secureLayer->sendSecure(static_cast<SocketType>(socket->socketDescriptor()), magic, 0, body);
}

void SocketManager::sendRegister(const QString& username, const QString& password) {
    if (!isConnected()) return;

    // The salt is chosen here, and the codes are made here: the server is
    // sent the credential and the codes' verifiers, and keeps those. Every
    // one of them is an Argon2 run, seconds together, so they are worked out
    // off the UI thread, which goes on drawing the wait meanwhile.
    struct Prepared {
        QString loginSalt, credential;
        QStringList codes, mnemonic;
        QJsonArray verifiers;
        QByteArray recoveryKey, recoverySalt;
        bool ok = false;
    };

    const QByteArray serverKey = currentServerIdentityKey();
    const quint64 generation = connectionGeneration_;
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [this, watcher, username, generation] {
        // Taken, not copied: wiping it then wipes the only copy.
        Prepared p = watcher->future().takeResult();
        watcher->deleteLater();

        auto forget = [&p] {
            synapsys::crypto::wipeOwned(p.credential);
            for (QString& code : p.codes) synapsys::crypto::wipeOwned(code);
            p.codes.clear();
            synapsys::crypto::wipeOwned(p.mnemonic);
        };

        if (!p.ok) {
            forget();
            messageController->processMessage("ERROR: Crypto init failed", MAGIC_ERROR);
            return;
        }

        // The connection it was made for has gone: nothing is sent on another.
        if (generation != connectionGeneration_ || !isConnected()) {
            forget();
            return;
        }

        wipePendingBackupCodes();
        pendingBackupCodes_ = p.codes;
        pendingSetId_ = setIdFor(p.verifiers);
        pendingMnemonic = p.mnemonic;

        // The code shown after the account is made is derived under the same salt.
        pendingRegisterSalt_ = p.loginSalt;

        QJsonObject obj;
        obj["username"]    = username;
        obj["password"]    = p.credential;
        obj["salt"]        = p.loginSalt;
        obj["verifiers"]   = p.verifiers;
        obj["recoveryKey"]  = QString::fromLatin1(p.recoveryKey.toHex());
        obj["recoverySalt"] = QString::fromLatin1(p.recoverySalt.toHex());
        obj["inviteCode"]   = pendingInviteCode;
        awaitedAnswers_.insert(MAGIC_REGISTER_RESPONSE);
        sendSecureRequest(MAGIC_REGISTER, QJsonDocument(obj).toJson(QJsonDocument::Compact));
        forget();
    });

    // A copy of its own, not one sharing the caller's buffer, so wiping it wipes it.
    auto secret = std::make_shared<QString>(password.constData(), password.size());
    watcher->setFuture(QtConcurrent::run([secret, serverKey] {
        Prepared p;
        try {
            p.loginSalt  = synapsys::auth::newLoginSalt();
            p.credential = synapsys::auth::loginCredential(*secret, p.loginSalt, serverKey);
            p.codes      = synapsys::auth::newBackupCodes();
            p.verifiers  = verifiersOf(p.codes);

            // A random salt, sent with the key and stored by the server, so the
            // derivation does not depend on a username that can change.
            p.recoverySalt = QByteArray(crypto_pwhash_SALTBYTES, 0);
            randombytes_buf(p.recoverySalt.data(), static_cast<size_t>(p.recoverySalt.size()));
            p.mnemonic = generateMnemonic();
            QByteArray privKey;
            deriveKeypairFromMnemonic(p.mnemonic, p.recoverySalt, p.recoveryKey, privKey);
            sodium_memzero(privKey.data(), static_cast<size_t>(privKey.size()));
            p.ok = true;
        } catch (const std::exception& e) {
            qWarning() << "Registration could not be prepared:" << e.what();
        }
        synapsys::crypto::wipeOwned(*secret);
        return p;
    }));
}

void SocketManager::sendMessage(const Message& msg, const QStringList& attachmentIds, const QJsonObject& forward) {
    if (!isConnected() || msg.content().isEmpty()) return;

    if (!messageController->hasChannelKey(msg.channelId())) {
        qWarning() << "Not sending to channel" << msg.channelId() << "- its key is not known";
        return;
    }

    uint32_t key = messageController->getChannelKey(msg.channelId());
    NCCrypt crypt(key);
    Message wireMsg(
        msg.username(),
        QString::fromStdString(crypt.msgEncrypt(msg.content().toStdString())),
        msg.channelId()
    );

    // Which roles it names, in the clear: the server decides which of them
    // may ping and stamps that on the message, as it does for @everyone.
    // A forward pings nobody, so names none.
    if (forward.isEmpty())
        wireMsg.setMentionRoles(synapsys::utils::MessageMarkup::mentionedRoles(synapsys::utils::MessageMarkup::body(msg.content())));
    QJsonObject body = wireMsg.toJsonObject();
    if (!attachmentIds.isEmpty()) body["attachments"] = QJsonArray::fromStringList(attachmentIds);
    if (!forward.isEmpty()) body["forward"] = forward;
    sendSecureRequest(MAGIC_CHAT_SEND, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

void SocketManager::sendUpdateProfile(
    const QString& userId, const QString& username,
    const QString& currentHash, const QString& newHash,
    const QString& email, const QString& base64Image,
    const std::optional<QString>& bio, const QString& bannerBase64, bool clearBanner,
    const std::optional<QString>& customStatus, const std::optional<QString>& displayName, bool clearAvatar)
{
    if (!isConnected()) return;

    // Kept until the server says yes: then it is what a retry logs in with.
    if (!newHash.isEmpty()) {
        synapsys::crypto::wipeOwned(pendingNewCredential_);
        pendingNewCredential_ = newHash;
    }

    QJsonObject obj;
    obj["userId"]   = userId;
    obj["username"] = username;
    obj["current"]  = currentHash;
    obj["new"]      = newHash;
    withLegacy(obj, QStringLiteral("current"), currentHash);
    withLegacy(obj, QStringLiteral("new"), newHash);
    obj["email"]    = email;
    obj["avatar"]   = base64Image;

    // Absent means untouched: the server only writes the bio when the key is there.
    if (bio) obj["bio"] = *bio;
    if (customStatus) obj["customStatus"] = *customStatus;
    if (displayName) obj["displayName"] = *displayName;
    if (!bannerBase64.isEmpty()) obj["banner"] = bannerBase64;
    if (clearBanner) obj["clearBanner"] = true;
    if (clearAvatar) obj["clearAvatar"] = true;
    sendSecureRequest(MAGIC_UPDATE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

template<typename Made, typename Work, typename Done>
void SocketManager::runCodeWork(const QString& currentHash, Work work, Done done) {
    const quint64 generation = connectionGeneration_;
    auto* watcher = new QFutureWatcher<Made>(this);
    // The old credential for it, taken now: credentialsFor() forgets it once its answer is handed on.
    auto legacy = std::make_shared<QString>(legacyFor_.value(currentHash));
    connect(watcher, &QFutureWatcher<Made>::finished, this, [this, watcher, generation, legacy, done] {
        Made made = watcher->future().takeResult();
        watcher->deleteLater();
        done(made, *legacy, generation != connectionGeneration_ || !isConnected());
    });
    watcher->setFuture(QtConcurrent::run(work));
}

void SocketManager::sendBackupCodeRegenerate(const QString& currentHash, std::optional<CodeWraps::Material> material) {
    if (!isConnected()) return;

    struct Made {
        QStringList codes;
        QJsonArray verifiers;
        CodeWraps::Made wraps;
        bool ok = false;
    };

    // What the codes wrap: given, or the account's as it is now.
    if (!material && codeMaterial_) material = codeMaterial_();
    auto held = std::make_shared<CodeWraps::Material>();
    if (material) {
        *held = *material;
        material->wipe();
    }

    // Made on a worker: a verifier is an Argon2id derivation, eight of them, and a wrap as many again.
    runCodeWork<Made>(currentHash, [held] {
        Made made;
        try {
            made.codes = synapsys::auth::newBackupCodes();
            made.verifiers = verifiersOf(made.codes);
            if (held->isValid()) {
                made.wraps = CodeWraps::makeAll(made.codes, *held);
                if (!made.wraps.ok) throw std::runtime_error("the code key could not be wrapped");
            }
            made.ok = true;
        } catch (const std::exception& e) {
            qWarning() << "Backup codes could not be made:" << e.what();
            synapsys::crypto::wipeOwned(made.codes);
        }
        held->wipe();
        return made;
    }, [this, currentHash](Made& made, QString& legacy, bool stale) {
        if (stale) {
            synapsys::crypto::wipeOwned(made.codes);
            return;
        }
        if (!made.ok) {
            messageController->processMessage(
                QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"), MAGIC_BACKUP_REGENERATE_RESPONSE);
            return;
        }

        sendCodeSet(MAGIC_BACKUP_REGENERATE, MAGIC_BACKUP_REGENERATE_RESPONSE, made.codes, made.verifiers, made.wraps, currentHash,
                    legacy, QJsonObject());
    });
}

void SocketManager::sendCodeWrapsSet(const QJsonArray& wraps, const QJsonObject& keyring, const QByteArray& setId) {
    if (!isConnected() || !sessionReady || !loggedIn_) return;
    awaitedAnswers_.insert(MAGIC_CODE_WRAPS_SET_RESPONSE);

    // The set they wrap, as the server names it: wraps of a set replaced meanwhile are refused (SET_MISMATCH).
    const QJsonObject body{ { "wraps", wraps }, { "keyring", keyring }, { "setId", QString::fromLatin1(setId.toBase64()) } };
    sendSecureRequest(MAGIC_CODE_WRAPS_SET, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

bool SocketManager::sendBackupCodeOpen(const QString& code) {
    if (!isConnected() || !sessionReady || !loggedIn_) return false;

    // On a worker: the verifier is an Argon2id derivation. The code stays here.
    auto typed = std::make_shared<QString>(code.constData(), code.size());
    const quint64 generation = connectionGeneration_;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, generation] {
        const QString verifier = watcher->future().result();
        watcher->deleteLater();
        // The connection it was for has gone: said here, as the server cannot.
        if (generation != connectionGeneration_ || !isConnected() || !sessionReady) {
            messageController->processMessage(QByteArrayLiteral("{\"error\":\"DISCONNECTED\"}"), MAGIC_BACKUP_CODE_OPEN_RESPONSE);
            return;
        }

        // Not a code at all: refused here, as the server would refuse it.
        if (verifier.isEmpty()) {
            queueFrame(MAGIC_BACKUP_CODE_OPEN_RESPONSE, QByteArrayLiteral("{\"error\":\"INVALID_CODE\"}"));
            return;
        }
        awaitedAnswers_.insert(MAGIC_BACKUP_CODE_OPEN_RESPONSE);
        sendSecureRequest(MAGIC_BACKUP_CODE_OPEN, QJsonDocument(QJsonObject{ { "verifier", verifier } }).toJson(QJsonDocument::Compact));
    });
    watcher->setFuture(QtConcurrent::run([typed] {
        QString verifier;
        try {
            verifier = synapsys::auth::backupCodeVerifier(*typed);
        } catch (const std::exception& e) {
            qWarning() << "The backup code's verifier could not be derived:" << e.what();
        }
        synapsys::crypto::wipeOwned(*typed);
        return verifier;
    }));
    return true;
}

QString SocketManager::takeLoginCredential() {
    QString out = loginCredential_;
    loginCredential_.clear();
    return out;
}

void SocketManager::forgetLoginCredential() {
    synapsys::crypto::wipeOwned(loginCredential_);
}

void SocketManager::sendAccountDelete(const QString& currentHash, bool removeMessages, bool removeMetadata) {
    if (!isConnected()) return;

    QJsonObject obj;
    obj["current"]        = currentHash;
    withLegacy(obj, QStringLiteral("current"), currentHash);
    obj["removeMessages"] = removeMessages;
    obj["removeMetadata"] = removeMetadata;
    sendSecureRequest(MAGIC_ACCOUNT_DELETE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendRecoveryProvision(const QString& currentHash) {
    if (!isConnected()) return;

    struct Made {
        QStringList mnemonic, codes;
        QByteArray pubKey, recoverySalt;
        QJsonArray verifiers;
        CodeWraps::Made wraps;
        bool ok = false;
    };

    // The codes wrap the code key when the account has one here; otherwise CODE_WRAPS_SET follows.
    auto held = std::make_shared<CodeWraps::Material>();
    if (codeMaterial_) {
        if (std::optional<CodeWraps::Material> m = codeMaterial_()) {
            *held = *m;
            m->wipe();
        }
    }

    // Made on a worker: the phrase's key and each code's verifier are
    // Argon2id derivations, seconds of them on a slow machine.
    runCodeWork<Made>(currentHash, [held] {
        Made made;
        QByteArray privKey;
        made.recoverySalt = QByteArray(crypto_pwhash_SALTBYTES, 0);
        randombytes_buf(made.recoverySalt.data(), static_cast<size_t>(made.recoverySalt.size()));
        try {
            made.mnemonic = generateMnemonic();
            deriveKeypairFromMnemonic(made.mnemonic, made.recoverySalt, made.pubKey, privKey);
            made.codes = synapsys::auth::newBackupCodes();
            made.verifiers = verifiersOf(made.codes);

            // Without wraps the set still goes: they follow once this device can make them.
            if (held->isValid()) made.wraps = CodeWraps::makeAll(made.codes, *held);
            made.ok = true;
        } catch (const std::exception& e) {
            qWarning() << "Keypair generation failed:" << e.what();
            synapsys::crypto::wipeOwned(made.codes);
            synapsys::crypto::wipeOwned(made.mnemonic);
        }
        if (!privKey.isEmpty()) sodium_memzero(privKey.data(), static_cast<size_t>(privKey.size()));
        held->wipe();
        return made;
    }, [this, currentHash](Made& made, QString& legacy, bool stale) {
        if (stale) {
            synapsys::crypto::wipeOwned(made.codes);
            synapsys::crypto::wipeOwned(made.mnemonic);
            return;
        }
        if (!made.ok) {
            messageController->processMessage(
                QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"), MAGIC_RECOVERY_PROVISION_RESPONSE);
            return;
        }

        sendCodeSet(MAGIC_RECOVERY_PROVISION, MAGIC_RECOVERY_PROVISION_RESPONSE, made.codes, made.verifiers, made.wraps, currentHash,
                    legacy, QJsonObject{ { "recoveryKey", QString::fromLatin1(made.pubKey.toHex()) },
                                         { "recoverySalt", QString::fromLatin1(made.recoverySalt.toHex()) } });
        pendingMnemonic = made.mnemonic;   // after sendCodeSet: it wipes the phrase of the set before
    });
}

bool SocketManager::queueFrame(quint32 magic, const QByteArray& body) {
    if (pendingFrames_.size() >= kMaxPendingFrames || pendingFrameBytes_ + body.size() > kMaxPendingBytes) return false;
    pendingFrames_.append({magic, body, connectionGeneration_});
    pendingFrameBytes_ += body.size();

    if (drainScheduled_) return true;
    drainScheduled_ = true;
    QMetaObject::invokeMethod(this, &SocketManager::drainPendingFrames, Qt::QueuedConnection);
    return true;
}

void SocketManager::holdFrames(bool hold) {
    framesHeld_ = hold;
    if (hold || pendingFrames_.isEmpty() || drainScheduled_) return;

    drainScheduled_ = true;
    QMetaObject::invokeMethod(this, &SocketManager::drainPendingFrames, Qt::QueuedConnection);
}

void SocketManager::drainPendingFrames() {
    drainScheduled_ = false;

    // A handler can open a modal, whose event loop delivers the next drain. The
    // outer call keeps the queue and picks up whatever arrives meanwhile.
    if (draining_) return;
    draining_ = true;
    const QScopeGuard resetDraining([this] { draining_ = false; });

    // Held, the queue waits for holdFrames(false), even one frame into a drain.
    while (!pendingFrames_.isEmpty() && !framesHeld_) {
        const PendingFrame frame = pendingFrames_.takeFirst();
        pendingFrameBytes_ -= frame.body.size();

        // Left from a connection that has ended while a handler waited.
        if (frame.generation != connectionGeneration_) continue;

        // A frame from the server's mailbox is told of once it is handled,
        // dropped as bad or as one seen already included; its row goes then.
        const MailboxMark mark = mailboxMarkOf(frame.magic, frame.body);
        if (mark.id != 0 && mailboxAck_[int(mark.table)].seen.count(mark.id)) continue;

        currentMailbox_ = mark;
        messageController->processMessage(frame.body, frame.magic);
        currentMailbox_ = MailboxMark();
        if (mark.id != 0 && frame.generation == connectionGeneration_) noteMailboxHandled(mark);
    }

    // A page of the mailbox is through: its acknowledgement does not wait for more.
    kickMailboxAck();

    // The connection ended while this drain waited on the user, or frames were held: they are through now.
    if (endedWhileDraining_ && pendingFrames_.isEmpty()) {
        endedWhileDraining_ = false;
        emit connectionFramesHandled();
    }
}

SocketManager::MailboxMark SocketManager::mailboxMarkOf(quint32 magic, const QByteArray& body) {
    MailboxMark mark;
    if (magic != MAGIC_DM_MESSAGE_RECEIVE && magic != MAGIC_DM_MESSAGE_EDIT_RECEIVE && magic != MAGIC_DM_REQUEST
        && magic != MAGIC_DM_MESSAGE_SENT_COPY
        && magic != MAGIC_DM_REQUEST_ACCEPT && magic != MAGIC_DM_REQUEST_REJECT && magic != MAGIC_DM_SESSION_END)
        return mark;

    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    const QString idText = obj.value("mailboxId").toString();
    const QString table = obj.value("mailbox").toString();

    // Decimal and plausible, or the frame is treated as one from no mailbox.
    static const QRegularExpression decimal(QStringLiteral("\\A[1-9][0-9]{0,17}\\z"));
    if (!decimal.match(idText).hasMatch()) return mark;
    if (table == QLatin1String("messages")) mark.table = MailboxTable::Messages;
    else if (table == QLatin1String("controls")) mark.table = MailboxTable::Controls;
    else return mark;

    mark.id = idText.toULongLong();
    return mark;
}

bool SocketManager::replayMailboxFrame(quint64 token, const std::function<void()>& handle) {
    // Handled again under its own mark: a handler that holds it holds this very frame (see holdMailboxFrame()).
    const MailboxMark before = currentMailbox_;
    const bool heldBefore = replayHeld_;
    MailboxMark mark;
    if (token != 0) {
        mark.table = (token >> 63) ? MailboxTable::Controls : MailboxTable::Messages;
        mark.id = token & ~(quint64(1) << 63);
    }
    currentMailbox_ = mark;
    replayHeld_ = false;
    handle();
    const bool held = replayHeld_ && token != 0;
    currentMailbox_ = before;
    replayHeld_ = heldBefore;
    return held;
}

quint64 SocketManager::holdMailboxFrame() {
    replayHeld_ = true;
    if (currentMailbox_.id == 0) return 0;

    mailboxAck_[int(currentMailbox_.table)].held.insert(currentMailbox_.id);
    return currentMailbox_.id | (currentMailbox_.table == MailboxTable::Controls ? (quint64(1) << 63) : 0);
}

void SocketManager::releaseMailboxFrame(quint64 token) {
    if (token == 0) return;

    const MailboxTable table = (token >> 63) ? MailboxTable::Controls : MailboxTable::Messages;
    const quint64 id = token & ~(quint64(1) << 63);
    if (mailboxAck_[int(table)].held.remove(id)) kickMailboxAck();
}

void SocketManager::noteMailboxHandled(const MailboxMark& mark) {
    // Nothing was done with it: the row stays for the next sign-in. The
    // acknowledgement counts everything up to an id, so one such frame also
    // keeps the later ones from being told of.
    if (!dmIdentityOpen_) {
        mailboxAckBlocked_ = true;
        return;
    }

    MailboxAck& a = mailboxAck_[int(mark.table)];
    if (mark.id > a.handled) a.handled = mark.id;

    // A row held while this connection was still draining the mailbox comes
    // live and again with the next page; the copy would meet a used ratchet key.
    constexpr std::size_t kMailboxSeenIds = 4096;
    a.seen.insert(mark.id);
    if (a.seen.size() > kMailboxSeenIds) a.seen.erase(a.seen.begin());
}

quint64 SocketManager::mailboxLevel(MailboxTable table) const {
    const MailboxAck& a = mailboxAck_[int(table)];
    quint64 level = a.handled;
    for (quint64 id : a.held)
        if (id - 1 < level) level = id - 1;
    return level;
}

void SocketManager::kickMailboxAck() {
    constexpr int kMailboxAckMs = 300;
    if (mailboxAckInFlight_ || !sessionReady || mailboxAckBlocked_) return;

    bool due = false;
    for (MailboxTable t : { MailboxTable::Messages, MailboxTable::Controls })
        if (mailboxLevel(t) > mailboxAck_[int(t)].acked) due = true;
    if (!due) return;

    // At most every kMailboxAckMs, the rest waiting for the one after it.
    const qint64 since = mailboxAckSince_.isValid() ? mailboxAckSince_.elapsed() : kMailboxAckMs;
    if (since >= kMailboxAckMs) {
        sendMailboxAck();
        return;
    }

    if (!mailboxAckTimer_) {
        mailboxAckTimer_ = new QTimer(this);
        mailboxAckTimer_->setSingleShot(true);
        connect(mailboxAckTimer_, &QTimer::timeout, this, &SocketManager::kickMailboxAck);
    }
    if (!mailboxAckTimer_->isActive()) mailboxAckTimer_->start(int(kMailboxAckMs - since));
}

void SocketManager::sendMailboxAck() {
    const quint64 messages = mailboxLevel(MailboxTable::Messages);
    const quint64 controls = mailboxLevel(MailboxTable::Controls);
    const quint64 generation = connectionGeneration_;
    mailboxAckInFlight_ = true;

    // Told only once what the handled frames changed is on disk: a row the
    // server has deleted is not sent again, and a ratchet step, or a message,
    // still in memory when the app ends would be lost with it. The session
    // files go first, then the histories, each on the thread that writes them.
    DmSessionStore::whenDurable(this, [this, generation, messages, controls](bool sessionsOk) {
        DmHistoryStore::whenDurable(this, [this, generation, messages, controls, sessionsOk](bool historyOk) {
            // The connection it was for has gone: its rows stay, and come again at the next sign-in.
            if (generation != connectionGeneration_) return;
            mailboxAckInFlight_ = false;

            // Nothing is told of what could not be written: it is handled again from the server's copy next time.
            if (!sessionsOk || !historyOk) {
                qWarning() << "Not acknowledging the mailbox: what it held could not be written";
                return;
            }

            QJsonObject ack;
            if (messages > mailboxAck_[int(MailboxTable::Messages)].acked) ack["messages"] = QString::number(messages);
            if (controls > mailboxAck_[int(MailboxTable::Controls)].acked) ack["controls"] = QString::number(controls);
            if (!ack.isEmpty() && sendRequest(MAGIC_DM_MAILBOX_ACK, ack)) {
                mailboxAck_[int(MailboxTable::Messages)].acked = std::max(mailboxAck_[int(MailboxTable::Messages)].acked, messages);
                mailboxAck_[int(MailboxTable::Controls)].acked = std::max(mailboxAck_[int(MailboxTable::Controls)].acked, controls);
                mailboxAckSince_.restart();
            }

            // More came while this waited.
            kickMailboxAck();
        });
    });
}

void SocketManager::resetMailboxAck() {
    mailboxAck_[0] = MailboxAck();
    mailboxAck_[1] = MailboxAck();
    currentMailbox_ = MailboxMark();
    mailboxAckInFlight_ = false;
    dmIdentityOpen_ = false;
    mailboxAckBlocked_ = false;
    mailboxAckSince_.invalidate();
    if (mailboxAckTimer_) mailboxAckTimer_->stop();
}

bool SocketManager::isConnected() const {
    return socket && socket->state() == QTcpSocket::ConnectedState;
}

void SocketManager::sendBackupCodeRecovery(
    const QString& serverId, const QString& host, quint16 port,
    const QString& accountId,
    const QString& code,
    const QString& newPassword)
{
    // Set after connecting, which disarms the retry and with it wipes
    // whatever was pending before.
    connectAndAuthenticate(serverId, host, port, PostHandshakeAction::BackupCodeRecovery);
    pendingBackupAccountId   = accountId;
    pendingBackupCode        = code;
    pendingBackupNewPassword = newPassword;
}

void SocketManager::sendSeedPhraseRecoveryRequest(
    const QString& serverId, const QString& host, quint16 port,
    const QString& accountId,
    const QStringList& phrase,
    const QString& newPassword)
{
    // Nothing is derived yet: the salt arrives with the challenge.
    connectAndAuthenticate(serverId, host, port, PostHandshakeAction::SeedPhraseRecovery);
    pendingRecoveryAccountId   = accountId;
    pendingRecoveryNewPassword = newPassword;
    pendingRecoveryPhrase      = phrase;
}

void SocketManager::sendUserManagementAction(const QString& action, const QString& userId, const QString& roleId) {
    if (!isConnected()) return;

    QJsonObject obj;
    obj["action"] = action;
    obj["userId"] = userId;
    if (!roleId.isEmpty()) obj["roleId"] = roleId;
    sendSecureRequest(MAGIC_USER_MGMT_ACTION, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendTimeout(const QString& userId, int seconds, const QString& reason) {
    if (!isConnected()) return;

    QJsonObject obj{ {"action", QStringLiteral("timeout")}, {"userId", userId}, {"seconds", seconds} };
    if (!reason.isEmpty()) obj["reason"] = reason;
    sendSecureRequest(MAGIC_USER_MGMT_ACTION, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendInvitePause(const QJsonObject& body) {
    if (!isConnected()) return;
    sendSecureRequest(MAGIC_INVITE_PAUSE, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

void SocketManager::sendInvitePauseGet() {
    if (!isConnected()) return;
    sendSecureRequest(MAGIC_INVITE_PAUSE_GET, QJsonDocument(QJsonObject()).toJson(QJsonDocument::Compact));
}

void SocketManager::sendInviteList() {
    if (!isConnected()) return;
    sendSecureRequest(MAGIC_INVITE_LIST, QJsonDocument(QJsonObject()).toJson(QJsonDocument::Compact));
}

void SocketManager::sendPlexusRequest(quint32 magic, const QJsonObject& body) {
    if (!isConnected()) return;

    // Only the page's own requests: never a link frame, which only a server sends to a server.
    switch (magic) {
        case MAGIC_PLEXUS_LINKS_FETCH:
        case MAGIC_PLEXUS_LINK_ADD:
        case MAGIC_PLEXUS_LINK_REMOVE:
        case MAGIC_PLEXUS_LINK_PAUSE:
        case MAGIC_PLEXUS_LINK_APPROVE:
        case MAGIC_PLEXUS_SERVER_BLOCK:
        case MAGIC_PLEXUS_USER_BLOCK:
            sendSecureRequest(magic, QJsonDocument(body).toJson(QJsonDocument::Compact));
            break;
        default:
            break;
    }
}

bool SocketManager::sendHubRequest(quint32 magic, const QJsonObject& body) {
    if (!isConnected()) return false;

    // Only what a client asks of its own server about hubs; the links' kinds are a server's alone.
    switch (magic) {
        case MAGIC_HUB_LIST:
        case MAGIC_HUB_JOIN:
        case MAGIC_HUB_LEAVE:
        case MAGIC_HUB_HISTORY:
        case MAGIC_HUB_MEMBERS:
        case MAGIC_HUB_OP:
        case MAGIC_HUB_UNSEND:
        case MAGIC_HUB_AVATAR:
        case MAGIC_HUB_ADMIN_FETCH:
        case MAGIC_HUB_NEW:
        case MAGIC_HUB_INVITE:
        case MAGIC_HUB_ANSWER:
        case MAGIC_HUB_WITHDRAW:
        case MAGIC_HUB_REMOVE_SERVER:
        case MAGIC_HUB_CLOSE:
        case MAGIC_HUB_MAY_JOIN:
        case MAGIC_HUB_CHANNEL:
        case MAGIC_HUB_PINS:          // protocol 65
        case MAGIC_HUB_THREADS:
        case MAGIC_HUB_ROLES:
        case MAGIC_HUB_ADMIN_ROLE:
        case MAGIC_HUB_SEARCH:        // protocol 66
        case MAGIC_HUB_CALL_TICKET:   // protocol 67
        case MAGIC_HUB_CALL_JOINED:
        case MAGIC_HUB_CALL_LEAVE:
        case MAGIC_HUB_CALL_SET:
        case MAGIC_HUB_CALL_MODERATE:
        case MAGIC_HUB_CALL_LIST:
        case MAGIC_HUB_ADMIN_MOVE:    // protocol 68
        case MAGIC_HUB_ADMIN_MOVE_ANSWER:
            sendSecureRequest(magic, QJsonDocument(body).toJson(QJsonDocument::Compact));
            return true;
        default:
            return false;
    }
}

void SocketManager::sendInviteRevoke(const QString& code) {
    if (!isConnected()) return;
    sendSecureRequest(MAGIC_INVITE_REVOKE, QJsonDocument(QJsonObject{ {"code", code} }).toJson(QJsonDocument::Compact));
}

void SocketManager::sendRoleManage(const QJsonObject& body) {
    if (!isConnected()) return;
    sendSecureRequest(MAGIC_ROLE_MANAGE, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

void SocketManager::sendInviteCreate(int hours) {
    if (!isConnected()) return;
    sendSecureRequest(MAGIC_INVITE_CREATE, QJsonDocument(QJsonObject{ {"hours", hours} }).toJson(QJsonDocument::Compact));
}

void SocketManager::sendAuditLogRequest(const QJsonObject& query) {
    if (!isConnected()) return;
    sendSecureRequest(MAGIC_AUDIT_LOG_REQUEST, QJsonDocument(query).toJson(QJsonDocument::Compact));
}

void SocketManager::forgetServerIdentity(const QString &serverId) {
    // The accounts known for it go with it: the user chose to start over
    // with this server.
    if (trustStore.hasPinnedKey(serverId))
        KnownAccounts::forgetServer(LocalVault::serverTag(trustStore.pinnedKey(serverId)));
    trustStore.forget(serverId);
}

void SocketManager::sendTypingStatus(const QString& channelId, bool isTyping) {
    if (!isConnected() || !sessionReady) return;
    QJsonObject obj;
    obj["channelId"] = channelId;
    sendSecureRequest(isTyping ? MAGIC_TYPING_START : MAGIC_TYPING_STOP, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendViewing(quint64 channelId) {
    if (!isConnected() || !sessionReady) return;
    sendSecureRequest(MAGIC_VIEWING, QJsonDocument(QJsonObject{ {"channelId", QString::number(channelId)} })
                                         .toJson(QJsonDocument::Compact));
}

void SocketManager::sendChannelViewers(quint64 channelId) {
    if (!isConnected() || !sessionReady) return;
    sendSecureRequest(MAGIC_CHANNEL_VIEWERS, QJsonDocument(QJsonObject{ {"channelId", QString::number(channelId)} })
                                                 .toJson(QJsonDocument::Compact));
}

void SocketManager::uploadDmPublicKey(const QString& publicKeyHex) {
    if (!isConnected() || !sessionReady) return;
    QJsonObject obj;
    obj["publicKey"] = publicKeyHex;
    sendSecureRequest(MAGIC_DM_KEY_UPLOAD, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::uploadDmIdentityKeys(const QString& dhPublicKeyHex, const QByteArray& signPublicKey, bool reset) {
    if (!isConnected() || !sessionReady) return;

    if (!loggedIn_) {
        // Registration leaves the connection open but unauthenticated, and the
        // server refuses this with NOT_CONNECTED. The next login provisions
        // again and uploads for real.
        qDebug() << "Not uploading DM identity keys yet: no login on this connection";
        return;
    }

    QJsonObject obj;
    obj["publicKey"] = dhPublicKeyHex;
    obj["signPublicKey"] = QString::fromLatin1(signPublicKey.toBase64());
    if (reset) obj["reset"] = true;
    sendSecureRequest(MAGIC_DM_KEY_UPLOAD, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// --- Linked devices ---

void SocketManager::takeDeviceNonce(const QJsonObject& answer) {
    if (!answer.contains("deviceNonce")) return;

    const QByteArray nonce = QByteArray::fromBase64(answer.value("deviceNonce").toString().toLatin1(),
                                                    QByteArray::AbortOnBase64DecodingErrors);
    if (nonce.size() == 32) deviceNonce_ = nonce;
    else qWarning() << "Ignoring a device nonce that is not 32 bytes";
}

bool SocketManager::sendDeviceHello(const QString& deviceId, const QByteArray& devicePublicKey, const QByteArray& signature) {
    // After a login only: the server names devices of accounts, and a
    // registration's connection has none yet.
    if (!isConnected() || !sessionReady || !loggedIn_ || deviceNonce_.isEmpty() || helloInFlight_) return false;

    // One HELLO at a time. The nonce stays until its answer comes, which hands out the next
    // (or, refused before the nonce was spent, the same one again).
    helloInFlight_ = true;

    const QJsonObject obj{
        {"deviceId", deviceId},
        {"devicePub", QString::fromLatin1(devicePublicKey.toBase64())},
        {"signature", QString::fromLatin1(signature.toBase64())},
    };
    sendSecureRequest(MAGIC_DEVICE_HELLO, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

void SocketManager::sendDeviceListPublish(const QJsonObject& list, const QStringList& removed, const QByteArray& admit) {
    if (!isConnected() || !sessionReady || !loggedIn_) return;
    QJsonObject obj = list;
    if (!removed.isEmpty()) obj["removed"] = QJsonArray::fromStringList(removed);
    if (!admit.isEmpty()) obj["admit"] = QString::fromLatin1(admit.toBase64());
    sendSecureRequest(MAGIC_DEVICE_LIST_PUBLISH, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

bool SocketManager::requestDeviceList(const QString& userId) {
    if (!isConnected() || !sessionReady || !loggedIn_) return false;
    QJsonObject obj;
    if (!addressFetch(obj, userId)) return false;
    sendSecureRequest(MAGIC_DEVICE_LIST_FETCH, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

void SocketManager::sendLinkWait(const QString& sid, const QString& platform) {
    if (!isConnected() || !sessionReady || !loggedIn_) return;
    sendSecureRequest(MAGIC_LINK_WAIT, QJsonDocument(QJsonObject{ {"sid", sid}, {"platform", platform} })
                                           .toJson(QJsonDocument::Compact));
}

void SocketManager::sendLinkJoin() {
    if (!isConnected() || !sessionReady || !loggedIn_) return;
    sendSecureRequest(MAGIC_LINK_JOIN, QByteArrayLiteral("{}"));
}

void SocketManager::sendLinkMessage(const QByteArray& payload, int ack) {
    if (!isConnected() || !sessionReady || !loggedIn_ || (payload.isEmpty() && ack <= 0)) return;
    QJsonObject obj;
    if (!payload.isEmpty()) obj["payload"] = QString::fromLatin1(payload.toBase64());
    if (ack > 0) obj["ack"] = ack;
    sendSecureRequest(MAGIC_LINK_MSG, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendLinkEnd(const QString& reason) {
    if (!isConnected() || !sessionReady || !loggedIn_) return;
    QJsonObject obj;
    if (!reason.isEmpty()) obj["reason"] = reason;
    sendSecureRequest(MAGIC_LINK_END, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

bool SocketManager::sendSyncFrame(quint32 magic, const QJsonObject& obj) {
    if (magic < MAGIC_SYNC_APPEND || magic > MAGIC_SYNC_PEER_END) return false;
    if (!isConnected() || !sessionReady || !loggedIn_) return false;
    sendSecureRequest(magic, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

bool SocketManager::sendKeyLogFrame(quint32 magic, const QJsonObject& obj) {
    if (magic != MAGIC_KEYLOG_HEAD && magic != MAGIC_KEYLOG_CONSISTENCY) return false;
    if (!isConnected() || !sessionReady || !loggedIn_) return false;
    sendSecureRequest(magic, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

void SocketManager::uploadPrekeys(const PrekeyService::SignedPrekey& spk,
                                   const QVector<PrekeyService::OneTimePrekey>& opks, bool replace) {
    if (!isConnected() || !sessionReady) return;

    if (!loggedIn_) {
        qDebug() << "Not uploading prekeys yet: no login on this connection";
        return;
    }

    QJsonObject spkObj;
    spkObj["keyId"]     = QString::number(spk.keyId);
    spkObj["publicKey"] = QString::fromLatin1(spk.publicKey.toBase64());
    spkObj["signature"] = QString::fromLatin1(spk.signature.toBase64());
    spkObj["createdAtMs"] = QString::number(spk.createdAtMs);

    QJsonArray opkArr;
    for (const auto& opk : opks) {
        QJsonObject o;
        o["keyId"]     = QString::number(opk.keyId);
        o["publicKey"] = QString::fromLatin1(opk.publicKey.toBase64());
        opkArr.push_back(o);
    }

    QJsonObject obj;
    obj["spk"]  = spkObj;
    obj["opks"] = opkArr;
    if (replace) obj["replace"] = true;
    sendSecureRequest(MAGIC_PREKEY_UPLOAD, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::requestPrekeyBundle(const QString& userId) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressFetch(obj, userId)) return;
    sendSecureRequest(MAGIC_PREKEY_BUNDLE_REQUEST, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// SocketManager.cpp
void SocketManager::requestDmIdentity(const QString& userId) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressFetch(obj, userId)) return;
    sendSecureRequest(MAGIC_DM_IDENTITY_REQUEST, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::requestAvatars(const QStringList& hashes) {
    if (hashes.isEmpty() || !isConnected()) return;

    static constexpr int kMaxAvatarRequest = 64;

    for (int start = 0; start < hashes.size(); start += kMaxAvatarRequest) {
        QJsonArray batch;
        for (int i = start; i < qMin(start + kMaxAvatarRequest, hashes.size()); ++i)
            batch.append(hashes.at(i));

        QJsonObject obj;
        obj["hashes"] = batch;
        sendSecureRequest(MAGIC_AVATAR_REQUEST, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }
}

QByteArray SocketManager::currentServerIdentityKey() const {
    return trustStore.pinnedKey(currentServerId);
}

QByteArray SocketManager::serverKeyOf(const QString& peerKey) const {
    // Someone here: this server's pinned key. Someone on a linked server: the key their server was pinned by
    // (PlexusPeersStore, from PEERS_FETCH); none known, none at all, and every check under it fails.
    if (peer::isRemote(peerKey)) return PlexusPeersStore::instance().keyOfTag(peer::tagOf(peerKey));
    return currentServerIdentityKey();
}

QString SocketManager::fingerprintOfPeer(const QString& peerKey) const {
    if (!peer::isRemote(peerKey)) return {};
    const auto server = PlexusPeersStore::instance().byTag(peer::tagOf(peerKey));
    return server ? server->fingerprint : QString();
}

bool SocketManager::addressTo(QJsonObject& obj, const QString& peerKey) const {
    // An address nobody was found at: nothing about it ever leaves this device.
    if (peer::isUnanswered(peerKey)) return false;
    if (controller::dmwire::address(obj, peerKey, fingerprintOfPeer(peerKey), "toUserId", "toServer")) return true;
    qWarning() << "DM: not sent - no linked server is known for" << peerKey;
    return false;
}

bool SocketManager::addressFetch(QJsonObject& obj, const QString& peerKey) const {
    if (peer::isUnanswered(peerKey)) return false;
    if (!controller::dmwire::address(obj, peerKey, fingerprintOfPeer(peerKey), "userId", "server")) {
        qWarning() << "DM: not asked - no linked server is known for" << peerKey;
        return false;
    }

    // From the size of that server's log this device holds, so its proofs need no round trip (17g-2a decision 9).
    if (peer::isRemote(peerKey)) {
        const auto held = KeyLogStore::instance().remoteHead(serverKeyOf(peerKey));
        obj["knownSize"] = static_cast<double>(held ? held->size : 0);
    }
    return true;
}

bool SocketManager::sendDmEnvelope(const QJsonObject& envelope, bool edit) {
    if (!isConnected() || !sessionReady) return false;

    // To someone on a linked server: the userId and their server, with the send id DmMessageController put in.
    QJsonObject frame = envelope;
    if (!addressTo(frame, envelope.value("toUserId").toString())) return false;
    if (peer::isRemote(envelope.value("toUserId").toString()) && !controller::dmwire::isSendId(frame.value("sendId").toString())) return false;
    sendSecureRequest(edit ? MAGIC_DM_MESSAGE_EDIT : MAGIC_DM_MESSAGE_SEND,
                      QJsonDocument(frame).toJson(QJsonDocument::Compact));
    return true;
}

bool SocketManager::sendPlexusDmFrame(quint32 magic, const QJsonObject& body) {
    if (!isConnected() || !sessionReady || !loggedIn_) return false;

    // Only a member's own Plexus DM frames: what a server says to a server never goes from here.
    switch (magic) {
        case MAGIC_PLEXUS_PEERS_FETCH:
        case MAGIC_PLEXUS_DM_LOOKUP:
        case MAGIC_PLEXUS_REQUESTS_SET:
        case MAGIC_PLEXUS_PROFILES_FETCH:
            sendSecureRequest(magic, QJsonDocument(body).toJson(QJsonDocument::Compact));
            return true;
        default:
            return false;
    }
}

void SocketManager::sendDmMailboxPreference(bool enabled) {
    if (!isConnected() || !sessionReady) return;
    QJsonObject obj;
    obj["enabled"] = enabled;
    sendSecureRequest(MAGIC_DM_MAILBOX_PREF_UPDATE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendPresence(const QJsonObject& fields) {
    if (!isConnected() || !sessionReady) return;
    sendSecureRequest(MAGIC_PRESENCE_SET, QJsonDocument(fields).toJson(QJsonDocument::Compact));
}

bool SocketManager::sendDmRequest(const QString& toUserId, const QString& toDeviceId, bool device,
                                  const QByteArray& ephemeralPublicKey, qint64 spkKeyId, bool hasOpk, qint64 opkKeyId,
                                  bool ephemeral, bool replaces, const QJsonObject& first) {
    if (!isConnected()) return false;

    QJsonObject obj;
    if (!addressTo(obj, toUserId)) return false;
    // A first message: to a linked server's person, or a friend request to someone here; never a device session's.
    if (!first.isEmpty() && !device) obj["first"] = first;
    obj["toDeviceId"]         = toDeviceId;
    obj["device"]             = device;
    if (device) obj["replaces"] = replaces;
    obj["ephemeralPublicKey"] = QString::fromLatin1(ephemeralPublicKey.toBase64());
    obj["spkKeyId"]           = QString::number(spkKeyId);
    if (hasOpk) obj["opkKeyId"] = QString::number(opkKeyId);
    obj["ephemeral"]          = ephemeral;
    sendSecureRequest(MAGIC_DM_REQUEST, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

void SocketManager::sendDmRequestAccept(const QString& toUserId, const QString& toDeviceId) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressTo(obj, toUserId)) return;
    obj["toDeviceId"] = toDeviceId;
    sendSecureRequest(MAGIC_DM_REQUEST_ACCEPT, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmRequestReject(const QString& toUserId, const QString& toDeviceId, const QString& reason) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressTo(obj, toUserId)) return;
    obj["toDeviceId"] = toDeviceId;
    if (!reason.isEmpty()) obj["reason"] = reason;
    sendSecureRequest(MAGIC_DM_REQUEST_REJECT, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendBlockSet(const QString& userId, bool blocked) {
    if (!isConnected()) return;

    // Someone here: {userId, blocked} as ever. A linked server's person: {server, userId, blocked}; an
    // address nobody was found at never leaves (BlockController keeps that one here).
    QJsonObject obj{ {"blocked", blocked} };
    if (peer::isUnanswered(userId) || !controller::dmwire::address(obj, userId, fingerprintOfPeer(userId), "userId", "server")) {
        qWarning() << "Block: not sent - no server is known for" << userId;
        return;
    }
    sendSecureRequest(MAGIC_BLOCK_SET, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmSessionEnd(const QString& toUserId) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressTo(obj, toUserId)) return;
    sendSecureRequest(MAGIC_DM_SESSION_END, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

