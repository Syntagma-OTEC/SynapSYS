#include "SocketManager.h"
#include "src/network/EndReasons.h"
#include "src/crypto/SecretWipe.h"
#include "src/content/MessageMarkup.h"

#include <QJsonArray>

#include <QScopeGuard>
#include <QApplication>

#include "src/model/Message.h"

#include "src/store/KnownAccounts.h"
#include "src/vault/LocalVault.h"
#include "src/store/KeyLogStore.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/network/wire/DmWire.h"
#include "src/content/TextSanitize.h"
#include <QDebug>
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
    /** @brief Has the kernel probe an idle connection, so a link that died silently is noticed. */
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
}

namespace {
    /** @brief Most bytes held from a server that has not yet proved who it is. */
    constexpr int kMaxHandshakeBytes = 4 * 1024 * 1024;

    /** @brief Most bytes held before the key is agreed. */
    constexpr int kMaxPreKeyBytes = 16 * 1024;

    /** @brief Most frames waiting to be handed on. */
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
    connect(messageController, &MessageController::loginSuccessful, this,
            [this](const User&) { onLoginSucceeded(); });

    connect(messageController, &MessageController::forcedDisconnectReceived, this,
        [this](const QString& reasonCode) {
            // Only the server's own verdicts: forcedDisconnectReceived also carries
            // local errors raised while a retry is in flight.
            if (synapsys::network::endsSession(reasonCode)) {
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
    currentServerId = serverId;
    currentHost = host;
    currentPort = port;
    pendingAction = action;
    quietProbe_ = action == PostHandshakeAction::Probe;
    signIn_.begin(username, password, credential, inviteCode, resumeToken);
    openConnection();
}

void SocketManager::openConnection() {
    if (secureLayer) {
        delete secureLayer;
        secureLayer = nullptr;
    }

    sessionReady = false;
    keyAgreed_ = false;
    handshakeCompleted = false;
    apoptosisArmed_ = false;
    sourceLink_.clear();
    rxBuffer.clear();
    clientNonce.clear();
    pendingServerEphemeralPub.clear();
    pendingServerIdentityKey.clear();
    pendingServerName.clear();

    try {
        secureLayer = new SecureLayer();
    } catch (const std::exception& e) {
        qWarning() << "SecureLayer creation failed:" << e.what();
        messageController->processMessage("ERROR: Crypto init failed", Magic::Error);
        return;
    }

    socket = new QTcpSocket(this);
    // Bounded until the server has proved who it is: while the trust
    // question is up, what it sends waits in the kernel, not in this process.
    socket->setReadBufferSize(kMaxHandshakeBytes);

    handshakeCompleted  = false;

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
                    // Who the server is comes inside the session. Its version is in the transcript it signs,
                    // so a relay cannot announce another one on its behalf.
                    const int proto = obj.value("proto").toInt(-1);
                    const int protoMin = obj.value("protoMin").toInt(-1);
                    if (!protocolAccepts(proto, protoMin)) {
                        qWarning() << "Server speaks protocol" << proto << "down to" << protoMin << "; this client" << int(kProtocolVersion);
                        endBeforeSession(protoMin > kProtocolVersion
                                             ? QCoreApplication::translate("SocketManager", "errorMsg.appTooOld")
                                             : QCoreApplication::translate("SocketManager", "errorMsg.serverTooOld"),
                                         true);
                        return;
                    }
                    pendingServerProtocol = static_cast<quint8>(proto);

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
                        socket->write(secureLayer->sealFrame(Magic::ServerInfoRequest, 0, QByteArrayLiteral("{}")));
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
            if (req.header.magic != Magic::ServerInfo || !pendingServerIdentityKey.isEmpty()) {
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

                if (req.header.magic == Magic::LoginSaltResponse) {
                    signIn_.onLoginSalt(plain);
                    continue;
                }

                if (req.header.magic == Magic::LoginResponse) {
                    // Only the one answer to a sign-in this connection sent.
                    // Unasked, it could carry a wipe mark or an account for a
                    // connection that never signed in (the one that only shows
                    // the registration form, say) and be acted on all the same.
                    if (!awaitedAnswers_.remove(Magic::LoginResponse)) {
                        qWarning() << "Ignoring a sign-in answer to a request this client did not make";
                        continue;
                    }

                    // Answered, whatever it says: nothing more is waited for.
                    setupTimer_->stop();

                    const QJsonObject login = QJsonDocument::fromJson(plain).object();
                    // Read as MessageController reads it, so no status it takes
                    // for a success can pass by the account check below.
                    const bool success = login.value("status").toString().toLower() == QLatin1String("success");

                    // The sign-in's part: a proof of work again, a refusal, the account check, the salt and token.
                    const SignIn::Next next = signIn_.onLoginAnswer(login, success);
                    if (next == SignIn::Next::Skip) continue;
                    if (next == SignIn::Next::Stop) return;

                    // What this connection's device signs to name itself (DEVICE_HELLO). A failed login holds none.
                    deviceNonce_.clear();
                    helloInFlight_ = false;
                    if (success) takeDeviceNonce(login);
                }

                // A new account the server names as one this device keeps a
                // vault for, or under another name than asked, is refused.
                // Answers only to what was asked on this connection: a recovery
                // answer unasked would end a live session, a registration one
                // would set up an account nobody made here.
                // A HELLO answer may hand out the nonce a second HELLO signs; every answer,
                // a refusal too, carries the one to sign next.
                if (req.header.magic == Magic::DeviceHelloResponse) {
                    helloInFlight_ = false;
                    takeDeviceNonce(QJsonDocument::fromJson(plain).object());
                }

                if (answersAskedOnly(req.header.magic) && !awaitedAnswers_.remove(req.header.magic)) {
                    qWarning() << "Ignoring an answer to a request this client did not make";
                    continue;
                }

                if (answersAskedOnly(req.header.magic)) setupTimer_->stop();

                if (req.header.magic == Magic::RegisterResponse && !signIn_.acceptRegisteredAccount(plain)) return;

                if (req.header.magic == Magic::RecoveryChallenge) {
                    signIn_.onRecoveryChallenge(plain);
                    continue;
                }

                // Two this client says to itself, never the server: a logout
                // (the server ends a session by closing it) and an unreachable
                // server. Coming from it, they would show the login over a live
                // session and clear what it holds.
                if (req.header.magic == Magic::Logout || req.header.magic == Magic::ErrorUnreachable) {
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
        if (!pendingServerIdentityKey.isEmpty()) return;

        connectionFailed(socket->errorString());
    });

    connect(socket, &QTcpSocket::disconnected, this, [this]() {
        qDebug() << "Socket disconnected";
        setupTimer_->stop();
        deviceNonce_.clear();
        helloInFlight_ = false;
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

        // The server's pre-login deadline ends the connection, not the question: its answer decides.
        if (!pendingServerIdentityKey.isEmpty()) return;

        if (reconnectArmed_) {
            // Not Magic::Logout, which would send the UI back to the login screen.
            scheduleReconnect();
            return;
        }

        messageController->processMessage(
            QApplication::translate("MessageController", "label.logoutMessage").toUtf8(),
            Magic::Logout
        );
    });

    qDebug() << "Connecting to server...";
    endpoints_.clear();
    endpointIndex_ = 0;
    reachedServer_ = false;

    // Looked up again every time, so a server that moved is followed.
    const quint64 generation = connectionGeneration_;
    resolver_->resolve(currentHost, currentPort, [this, generation](const QList<Endpoint>& endpoints) {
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
        Magic::ErrorUnreachable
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
        pendingServerProtocol);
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
    const QString source = info.value("source").toString();
    const bool web = source.startsWith(QLatin1String("https://")) || source.startsWith(QLatin1String("http://"));
    sourceLink_ = web && source.size() <= 512 ? source : QString();

    // Checked as signed, shown cleaned: one line, nothing invisible, short
    // enough that it cannot pose as the fingerprint or the question around it.
    const QString shownName = synapsys::text::serverName(serverName);
    announcedName_ = shownName;

    if (!trustStore.hasPinnedKey(currentServerId)) {
        pendingServerIdentityKey  = identityKey;
        pendingServerName         = shownName;

        // The user's time, not the server's: nothing is waited for meanwhile.
        setupTimer_->stop();

        // Asked after this read: the question waits in a nested loop, which must not run inside the socket's read.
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
    if (pendingAction == PostHandshakeAction::Probe) {
        // Learned what was wanted: hung up after this read, unless another connection came meanwhile.
        const quint64 generation = connectionGeneration_;
        QMetaObject::invokeMethod(this, [this, generation] {
            if (generation == connectionGeneration_) disconnectFromServer();
        }, Qt::QueuedConnection);
    } else if (pendingAction == PostHandshakeAction::None) {
        qWarning() << "Handshake OK but no pending action.";
        asked = false;
    } else {
        asked = signIn_.afterHandshake(pendingAction);
    }

    // A connection that only shows a form has nothing to wait for.
    if (!asked) setupTimer_->stop();

    pendingAction = PostHandshakeAction::None;

    // The name and the credential stay until the login is answered: the
    // salt round trip comes first, and the session keeps both for a retry.
}

void SocketManager::sendLogout() {
    if (!canSend()) return;

    // Ends the session's chain of resume tokens on the server, which closes
    // the connection without an answer.
    secureLayer->sendSecure(static_cast<SocketType>(socket->socketDescriptor()), Magic::Logout, 0, QJsonObject());
}

void SocketManager::onLoginSucceeded() {
    signIn_.onLoginSucceeded();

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
            Magic::Logout
        );
        emit reconnectAbandoned();
        return;
    }

    reconnecting_ = true;
    ++reconnectAttempt_;

    int delayMs = static_cast<int>(kReconnect.after(reconnectAttempt_));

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
    signIn_.logBackIn();
}

void SocketManager::onReconnectLoginFailed(const QString& error) {
    if (SignIn::refusalPasses(error)) {
        rxBuffer.clear();
        socket->abort();
        return;
    }

    // Anything else: the session cannot be had back without the password.
    disarmReconnect();
    teardownSocket();
    messageController->processMessage(
        QApplication::translate("MessageController", "label.logoutMessage").toUtf8(),
        Magic::Logout
    );
    emit reconnectRefused();
}

void SocketManager::disarmReconnect() {
    reconnectArmed_   = false;
    reconnecting_     = false;
    reconnectAttempt_ = 0;
    if (reconnectTimer_) reconnectTimer_->stop();

    signIn_.forgetSession();
    account_.endSession();
    signIn_.wipe();
    account_.wipe();
}

bool SocketManager::confirmNewServerIdentity(const QString& serverId, bool trust) {
    // A late answer, about another connection or server: it must not end the one that is up now.
    if (pendingServerIdentityKey.isEmpty() || serverId != currentServerId) return false;

    if (!trust) {
        disconnectFromServer();
        pendingServerEphemeralPub.clear();
        pendingServerIdentityKey.clear();
        pendingServerName.clear();
        return false;
    }

    trustStore.trust(currentServerId, pendingServerIdentityKey);
    pendingServerIdentityKey.clear();
    pendingServerName.clear();

    // Hung up while the user read: the same sign-in again, and the pinned key must match there.
    if (!isConnected()) {
        teardownSocket(true);
        openConnection();
        return true;
    }
    setupTimer_->start();
    finishHandshake();
    return true;
}

bool SocketManager::answersAskedOnly(Magic magic) {
    return magic == Magic::RegisterResponse || magic == Magic::RecoveryResponse
        || magic == Magic::BackupRecoveryResponse || magic == Magic::BackupRegenerateResponse
        || magic == Magic::RecoveryProvisionResponse || magic == Magic::ApoptosisSetResponse
        || magic == Magic::ApoptosisRemoveResponse || magic == Magic::BackupCodeOpenResponse
        || magic == Magic::CodeWrapsSetResponse || magic == Magic::KeyringSetResponse || magic == Magic::DataExportResponse;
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
            QApplication::translate("MessageController", "label.logoutMessage").toUtf8(), Magic::Logout);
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

void SocketManager::teardownSocket(bool keepSignIn) {
    loggedIn_ = false;
    deviceNonce_.clear();
    helloInFlight_ = false;

    // A lookup or a move to the next endpoint still under way is for a
    // connection that is over.
    if (resolver_) resolver_->cancel();
    if (endpointTimer_) endpointTimer_->stop();
    if (setupTimer_) setupTimer_->stop();
    endpoints_.clear();
    endpointIndex_ = 0;
    reachedServer_ = false;

    // Whatever was waiting on this connection will not be answered on it.
    if (!keepSignIn) {
        signIn_.wipe();
        account_.wipe();
    }
    abandonIdentityQuestion();
    signIn_.awaitingRecoveryChallenge_ = false;

    // Whatever the old connection sent and nobody has handled yet is its own,
    // and is not handed on once it has ended.
    ++connectionGeneration_;
    pendingFrames_.clear();
    pendingFrameBytes_ = 0;
    framesHeld_ = false;
    awaitedAnswers_.clear();
    mailbox_.reset();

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

void SocketManager::sendSecureRequest(Magic magic, const QByteArray& plainBody, quint8 /*layerFlags*/) {
    if (!isConnected()) {
        // The one place a refused send is reported. Every caller used to check
        // as well, so the user saw the same failure twice.
        qWarning().nospace()
            << "Refusing to send magic 0x" << Qt::hex << magic << Qt::dec
            << ": socket is " << (socket ? "not connected" : "gone");
        messageController->processMessage("ERROR: Not connected to the server", Magic::Error);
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

bool SocketManager::sendRequest(Magic magic, const QJsonObject& body) {
    if (!canSend()) return false;
    return secureLayer->sendSecure(static_cast<SocketType>(socket->socketDescriptor()), magic, 0, body);
}

void SocketManager::sendMessage(const Message& msg, const QStringList& attachmentIds, const QJsonObject& forward) {
    if (!isConnected() || msg.content().isEmpty()) return;

    if (!messageController->hasChannelKey(msg.channelId())) {
        qWarning() << "Not sending to channel" << msg.channelId() << "- its key is not known";
        return;
    }

    Message wireMsg(msg.username(), messageController->wrap(msg.channelId(), msg.content()), msg.channelId());

    // Which roles it names, in the clear: the server decides which of them
    // may ping and stamps that on the message, as it does for @everyone.
    // A forward pings nobody, so names none.
    if (forward.isEmpty())
        wireMsg.setMentionRoles(synapsys::utils::MessageMarkup::mentionedRoles(synapsys::utils::MessageMarkup::body(msg.content())));
    QJsonObject body = wireMsg.toJsonObject();
    if (!attachmentIds.isEmpty()) body["attachments"] = QJsonArray::fromStringList(attachmentIds);
    if (!forward.isEmpty()) body["forward"] = forward;
    sendSecureRequest(Magic::ChatSend, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

void SocketManager::sendUpdateProfile(
    quint64 userId, const QString& username,
    const QString& currentHash, const QString& newHash,
    const QString& email, const QString& base64Image,
    const std::optional<QString>& bio, const QString& bannerBase64, bool clearBanner,
    const std::optional<QString>& customStatus, const std::optional<QString>& displayName, bool clearAvatar)
{
    if (!isConnected()) return;

    // Kept until the server says yes: then it is what a retry logs in with.
    if (!newHash.isEmpty()) {
        synapsys::crypto::wipeOwned(signIn_.pendingNewCredential_);
        signIn_.pendingNewCredential_ = newHash;
    }

    QJsonObject obj;
    obj["userId"]   = QString::number(userId);
    obj["username"] = username;
    obj["current"]  = currentHash;
    obj["new"]      = newHash;
    signIn_.withLegacy(obj, QStringLiteral("current"), currentHash);
    signIn_.withLegacy(obj, QStringLiteral("new"), newHash);
    obj["email"]    = email;
    obj["avatar"]   = base64Image;

    // Absent means untouched: the server only writes the bio when the key is there.
    if (bio) obj["bio"] = *bio;
    if (customStatus) obj["customStatus"] = *customStatus;
    if (displayName) obj["displayName"] = *displayName;
    if (!bannerBase64.isEmpty()) obj["banner"] = bannerBase64;
    if (clearBanner) obj["clearBanner"] = true;
    if (clearAvatar) obj["clearAvatar"] = true;
    sendSecureRequest(Magic::Update, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

bool SocketManager::queueFrame(Magic magic, const QByteArray& body) {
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

        mailbox_.handle(frame.magic, frame.body, *messageController);
    }

    // A page of the mailbox is through: its acknowledgement does not wait for more.
    mailbox_.kick();

    // The connection ended while this drain waited on the user, or frames were held: they are through now.
    if (endedWhileDraining_ && pendingFrames_.isEmpty()) {
        endedWhileDraining_ = false;
        emit connectionFramesHandled();
    }
}

bool SocketManager::isConnected() const {
    return socket && socket->state() == QTcpSocket::ConnectedState;
}

void SocketManager::sendPlexusRequest(Magic magic, const QJsonObject& body) {
    if (!isConnected()) return;

    // Only the page's own requests: never a link frame, which only a server sends to a server.
    switch (magic) {
        case Magic::PlexusLinksFetch:
        case Magic::PlexusLinkAdd:
        case Magic::PlexusLinkRemove:
        case Magic::PlexusLinkPause:
        case Magic::PlexusLinkApprove:
        case Magic::PlexusServerBlock:
        case Magic::PlexusUserBlock:
            sendSecureRequest(magic, QJsonDocument(body).toJson(QJsonDocument::Compact));
            break;
        default:
            break;
    }
}

bool SocketManager::sendHubRequest(Magic magic, const QJsonObject& body) {
    if (!isConnected()) return false;

    // Only what a client asks of its own server about hubs; the links' kinds are a server's alone.
    switch (magic) {
        case Magic::HubList:
        case Magic::HubJoin:
        case Magic::HubLeave:
        case Magic::HubHistory:
        case Magic::HubMembers:
        case Magic::HubOp:
        case Magic::HubUnsend:
        case Magic::HubAvatar:
        case Magic::HubAdminFetch:
        case Magic::HubNew:
        case Magic::HubInvite:
        case Magic::HubAnswer:
        case Magic::HubWithdraw:
        case Magic::HubRemoveServer:
        case Magic::HubClose:
        case Magic::HubMayJoin:
        case Magic::HubChannel:
        case Magic::HubPins:          // protocol 65
        case Magic::HubThreads:
        case Magic::HubRoles:
        case Magic::HubAdminRole:
        case Magic::HubSearch:        // protocol 66
        case Magic::HubCallTicket:   // protocol 67
        case Magic::HubCallJoined:
        case Magic::HubCallLeave:
        case Magic::HubCallSet:
        case Magic::HubCallModerate:
        case Magic::HubCallList:
        case Magic::HubAdminMove:    // protocol 68
        case Magic::HubAdminMoveAnswer:
            sendSecureRequest(magic, QJsonDocument(body).toJson(QJsonDocument::Compact));
            return true;
        default:
            return false;
    }
}

void SocketManager::forgetServerIdentity(const QString &serverId) {
    // The accounts known for it go with it: the user chose to start over
    // with this server.
    if (trustStore.hasPinnedKey(serverId))
        KnownAccounts::forgetServer(LocalVault::serverTag(trustStore.pinnedKey(serverId)));
    trustStore.forget(serverId);
}

void SocketManager::uploadDmIdentityKeys(const QString& dhPublicKeyHex, const QByteArray& signPublicKey, bool reset) {
    if (!canSend()) return;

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
    sendSecureRequest(Magic::DmKeyUpload, QJsonDocument(obj).toJson(QJsonDocument::Compact));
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
    if (!canSend() || !loggedIn_ || deviceNonce_.isEmpty() || helloInFlight_) return false;

    // One HELLO at a time. The nonce stays until its answer comes, which hands out the next
    // (or, refused before the nonce was spent, the same one again).
    helloInFlight_ = true;

    const QJsonObject obj{
        {"deviceId", deviceId},
        {"devicePub", QString::fromLatin1(devicePublicKey.toBase64())},
        {"signature", QString::fromLatin1(signature.toBase64())},
    };
    sendSecureRequest(Magic::DeviceHello, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

void SocketManager::sendDeviceListPublish(const QJsonObject& list, const QStringList& removed, const QByteArray& admit) {
    if (!canSend() || !loggedIn_) return;
    QJsonObject obj = list;
    if (!removed.isEmpty()) obj["removed"] = QJsonArray::fromStringList(removed);
    if (!admit.isEmpty()) obj["admit"] = QString::fromLatin1(admit.toBase64());
    sendSecureRequest(Magic::DeviceListPublish, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

bool SocketManager::requestDeviceList(const QString& peerKey) {
    if (!canSend() || !loggedIn_) return false;
    QJsonObject obj;
    if (!addressFetch(obj, peerKey)) return false;
    sendSecureRequest(Magic::DeviceListFetch, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

void SocketManager::sendLinkWait(const QString& sid, const QString& platform) {
    if (!canSend() || !loggedIn_) return;
    sendSecureRequest(Magic::LinkWait, QJsonDocument(QJsonObject{ {"sid", sid}, {"platform", platform} })
                                           .toJson(QJsonDocument::Compact));
}

void SocketManager::sendLinkJoin() {
    if (!canSend() || !loggedIn_) return;
    sendSecureRequest(Magic::LinkJoin, QByteArrayLiteral("{}"));
}

void SocketManager::sendLinkMessage(const QByteArray& payload, int ack) {
    if (!canSend() || !loggedIn_ || (payload.isEmpty() && ack <= 0)) return;
    QJsonObject obj;
    if (!payload.isEmpty()) obj["payload"] = QString::fromLatin1(payload.toBase64());
    if (ack > 0) obj["ack"] = ack;
    sendSecureRequest(Magic::LinkMsg, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendLinkEnd(const QString& reason) {
    if (!canSend() || !loggedIn_) return;
    QJsonObject obj;
    if (!reason.isEmpty()) obj["reason"] = reason;
    sendSecureRequest(Magic::LinkEnd, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

bool SocketManager::sendSyncFrame(Magic magic, const QJsonObject& obj) {
    if (magic < Magic::SyncAppend || magic > Magic::SyncPeerEnd) return false;
    if (!canSend() || !loggedIn_) return false;
    sendSecureRequest(magic, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

bool SocketManager::sendKeyLogFrame(Magic magic, const QJsonObject& obj) {
    if (magic != Magic::KeylogHead && magic != Magic::KeylogConsistency) return false;
    if (!canSend() || !loggedIn_) return false;
    sendSecureRequest(magic, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

void SocketManager::uploadPrekeys(const PrekeyService::SignedPrekey& spk,
                                   const QVector<PrekeyService::OneTimePrekey>& opks, bool replace) {
    if (!canSend()) return;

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
    sendSecureRequest(Magic::PrekeyUpload, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::requestPrekeyBundle(const QString& peerKey) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressFetch(obj, peerKey)) return;
    sendSecureRequest(Magic::PrekeyBundleRequest, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// SocketManager.cpp
void SocketManager::requestDmIdentity(const QString& peerKey) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressFetch(obj, peerKey)) return;
    sendSecureRequest(Magic::DmIdentityRequest, QJsonDocument(obj).toJson(QJsonDocument::Compact));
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
        sendSecureRequest(Magic::AvatarRequest, QJsonDocument(obj).toJson(QJsonDocument::Compact));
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

    // From the size of that server's log this device holds, so its proofs need no round trip.
    if (peer::isRemote(peerKey)) {
        const auto held = KeyLogStore::instance().remoteHead(serverKeyOf(peerKey));
        obj["knownSize"] = static_cast<double>(held ? held->size : 0);
    }
    return true;
}

bool SocketManager::sendDmEnvelope(const QJsonObject& envelope, bool edit) {
    if (!canSend()) return false;

    // To someone on a linked server: the userId and their server, with the send id DmMessageController put in.
    QJsonObject frame = envelope;
    if (!addressTo(frame, envelope.value("toUserId").toString())) return false;
    if (peer::isRemote(envelope.value("toUserId").toString()) && !controller::dmwire::isSendId(frame.value("sendId").toString())) return false;
    sendSecureRequest(edit ? Magic::DmMessageEdit : Magic::DmMessageSend,
                      QJsonDocument(frame).toJson(QJsonDocument::Compact));
    return true;
}

bool SocketManager::sendPlexusDmFrame(Magic magic, const QJsonObject& body) {
    if (!canSend() || !loggedIn_) return false;

    // Only a member's own Plexus DM frames: what a server says to a server never goes from here.
    switch (magic) {
        case Magic::PlexusPeersFetch:
        case Magic::PlexusDmLookup:
        case Magic::PlexusRequestsSet:
        case Magic::PlexusProfilesFetch:
            sendSecureRequest(magic, QJsonDocument(body).toJson(QJsonDocument::Compact));
            return true;
        default:
            return false;
    }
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
    sendSecureRequest(Magic::DmRequest, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

void SocketManager::sendDmRequestAccept(const QString& toUserId, const QString& toDeviceId) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressTo(obj, toUserId)) return;
    obj["toDeviceId"] = toDeviceId;
    sendSecureRequest(Magic::DmRequestAccept, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmRequestReject(const QString& toUserId, const QString& toDeviceId, const QString& reason) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressTo(obj, toUserId)) return;
    obj["toDeviceId"] = toDeviceId;
    if (!reason.isEmpty()) obj["reason"] = reason;
    sendSecureRequest(Magic::DmRequestReject, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendBlockSet(const QString& peerKey, bool blocked) {
    if (!isConnected()) return;

    // Someone here: {userId, blocked} as ever. A linked server's person: {server, userId, blocked}; an
    // address nobody was found at never leaves (BlockController keeps that one here).
    QJsonObject obj{ {"blocked", blocked} };
    if (peer::isUnanswered(peerKey) || !controller::dmwire::address(obj, peerKey, fingerprintOfPeer(peerKey), "userId", "server")) {
        qWarning() << "Block: not sent - no server is known for" << peerKey;
        return;
    }
    sendSecureRequest(Magic::BlockSet, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmSessionEnd(const QString& toUserId) {
    if (!isConnected()) return;
    QJsonObject obj;
    if (!addressTo(obj, toUserId)) return;
    sendSecureRequest(Magic::DmSessionEnd, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

