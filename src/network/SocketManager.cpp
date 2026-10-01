#include "SocketManager.h"
#include "src/utils/MessageMarkup.h"

#include <QJsonArray>

#include <QScopeGuard>
#include <QApplication>

#include "src/model/Message.h"
#include "src/utils/NCCrypt.h"

#include "src/utils/Bip39.h"
#include "src/utils/AuthUtils.h"
#include <QDebug>
#include <sodium.h>

using synapsys::model::Message;
using synapsys::network::SocketManager;
using namespace synapsys::crypto;

namespace {
    /** @brief Most bytes held from a server that has not yet proved who it is. */
    constexpr int kMaxHandshakeBytes = 4 * 1024 * 1024;
}

SocketManager::~SocketManager() {
    disconnectFromServer();
}

SocketManager::SocketManager(MessageController* messageController, QObject* parent)
    : QObject(parent), socket(nullptr), messageController(messageController)
{
    // Wired once: MessageController outlives every socket, so connecting these
    // per connection attempt added a handler each time.
    connect(messageController, &MessageController::registerSuccessful, this,
        [this](const User& user, const QString& accountId, const QStringList& backupCodes) {
            emit registrationComplete(user, accountId, backupCodes, pendingMnemonic);
            pendingMnemonic.clear();
        }
    );

    connect(messageController, &MessageController::recoveryProvisioned, this,
        [this](const QStringList& backupCodes) {
            emit recoveryProvisioned(backupCodes, pendingMnemonic);
            pendingMnemonic.clear();
        }
    );
    connect(messageController, &MessageController::recoveryProvisionFailed, this,
            [this](const QString&) { pendingMnemonic.clear(); });

    connect(messageController, &MessageController::loginSuccessful, this,
            [this](const User&) { onLoginSucceeded(); });

    connect(messageController, &MessageController::forcedDisconnectReceived, this,
        [this](const QString& reasonCode) {
            // Only the server's own verdicts: forcedDisconnectReceived also carries
            // local errors raised while a retry is in flight.
            if (reasonCode == QLatin1String("KICKED_BY_ADMIN") ||
                reasonCode == QLatin1String("BANNED_BY_ADMIN") ||
                reasonCode == QLatin1String("ACCOUNT_DELETED")) {
                disarmReconnect();
            }
        }
    );
}

void SocketManager::connectAndAuthenticate(
    const QString& serverId, const QString& host, quint16 port,
    PostHandshakeAction action,
    const QString& username,
    const QString& passwordHash,
    const QString& inviteCode
) {
    // The user chose this, so whatever we were trying to get back to is over.
    disarmReconnect();
    beginConnection(serverId, host, port, action, username, passwordHash, inviteCode);
}

void SocketManager::beginConnection(
    const QString& serverId, const QString& host, quint16 port,
    PostHandshakeAction action,
    const QString& username,
    const QString& passwordHash,
    const QString& inviteCode
) {
    teardownSocket();

    if (secureLayer) {
        delete secureLayer;
        secureLayer = nullptr;
    }
    sessionReady = false;
    handshakeCompleted = false;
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

    handshakeCompleted  = false;
    pendingAction       = action;
    pendingUsername     = username;
    pendingPasswordHash = passwordHash;

    connect(socket, &QTcpSocket::connected, this, [this]() {
        qDebug() << "Socket connected";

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

        if (!handshakeCompleted) {
            // Before the identity is checked the peer is nobody in particular,
            // and what it may make this side hold is bounded: a handshake with
            // an icon is well under this, and anything larger is not one.
            if (rxBuffer.size() > kMaxHandshakeBytes) {
                qWarning() << "Dropping the connection - too much data before a handshake";
                rxBuffer.clear();
                disconnectFromServer();
                emit serverUnreachable("The server did not complete the handshake.");
                return;
            }
            QJsonDocument doc = QJsonDocument::fromJson(rxBuffer);
            if (!doc.isNull() && doc.isObject()) {
                auto obj = doc.object();

                // Pre-handshake refusal, so plain JSON: no session key exists yet.
                if (obj.value("type").toString() == "SERVER_FULL") {
                    emit serverUnreachable(
                        QCoreApplication::translate("SocketManager", "errorMsg.serverFull"));
                    disconnectFromServer();
                    return;
                }

                if (obj.value("type").toString() == "HANDSHAKE_OK"
                    && obj.contains("pubkey") && obj.contains("identityKey")
                    && obj.contains("serverName") && obj.contains("signature")) {

                    QByteArray serverPub   = QByteArray::fromBase64(obj.value("pubkey").toString().toLatin1());
                    QByteArray identityKey = QByteArray::fromBase64(obj.value("identityKey").toString().toLatin1());
                    QByteArray signature   = QByteArray::fromBase64(obj.value("signature").toString().toLatin1());
                    QString    serverName  = obj.value("serverName").toString();
                    QString    iconB64     = obj.value("icon").toString();
                    QByteArray iconBytes   = iconB64.isEmpty() ? QByteArray() :  QByteArray::fromBase64(iconB64.toLatin1());

                    // The version is in the signed transcript, so what the
                    // server said and what we run have to be the same one:
                    // a relay cannot announce an older protocol on its behalf.
                    const int proto = obj.value("proto").toInt(-1);
                    if (proto != static_cast<int>(kProtocolVersion)) {
                        qWarning() << "Server speaks protocol" << proto << "; this client speaks" << kProtocolVersion;
                        emit serverUnreachable(tr("The server speaks a different protocol version. Refusing to connect."));
                        disconnectFromServer();
                        return;
                    }

                    QByteArray iconHash;
                    if (!iconBytes.isEmpty()) {
                        iconHash.resize(crypto_generichash_BYTES);
                        crypto_generichash(
                            reinterpret_cast<unsigned char*>(iconHash.data()), iconHash.size(),
                            reinterpret_cast<const unsigned char*>(iconBytes.constData()), iconBytes.size(),
                            nullptr, 0
                        );
                    }

                    // Our own ephemeral key is in the transcript too, so a relay
                    // that swapped it toward the server fails here.
                    QByteArray signedMessage = handshakeTranscript(
                        clientNonce, secureLayer->getPublicKey(), serverPub, serverName.toUtf8(), iconHash,
                        static_cast<quint8>(proto));
                    bool sigValid = identityKey.size() == crypto_sign_PUBLICKEYBYTES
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

                    if (!trustStore.hasPinnedKey(currentServerId)) {
                        pendingServerEphemeralPub = serverPub;
                        pendingServerIdentityKey  = identityKey;
                        pendingServerName         = serverName;
                        emit newServerIdentityDiscovered(currentServerId, serverName, ServerTrustStore::fingerprint(identityKey));
                        return;
                    }

                    QByteArray pinned = trustStore.pinnedKey(currentServerId);
                    if (pinned != identityKey) {
                        qWarning() << "Server identity key CHANGED for" << currentServerId;
                        emit serverIdentityChanged(currentServerId,
                            ServerTrustStore::fingerprint(pinned),
                            ServerTrustStore::fingerprint(identityKey));
                        disconnectFromServer();
                        return;
                    }

                    finishHandshake(serverPub);
                    return;
                }
            }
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

                if (req.header.magic == MAGIC_RECOVERY_CHALLENGE) {
                    QJsonDocument doc = QJsonDocument::fromJson(plain);
                    if (doc.isObject() && doc.object().contains("challenge")) {
                        QByteArray challenge = QByteArray::fromHex(
                            doc.object()["challenge"].toString().toLatin1()
                        );
                        const QByteArray salt = QByteArray::fromHex(doc.object()["salt"].toString().toLatin1());

                        // Derived here, from the phrase and the salt the server
                        // holds for this account, and discarded straight after.
                        QByteArray signature;
                        try {
                            QByteArray pubKey, privKey;
                            deriveKeypairFromMnemonic(pendingRecoveryPhrase, salt, pubKey, privKey);
                            signature = signChallenge(challenge, privKey);
                            sodium_memzero(privKey.data(), privKey.size());
                        } catch (const std::exception& e) {
                            qWarning() << "Challenge signing failed:" << e.what();
                            pendingRecoveryPhrase.clear();
                            QJsonObject err;
                            err["error"] = "Signing failed";
                            queueFrame(MAGIC_RECOVERY_RESPONSE, QJsonDocument(err).toJson(QJsonDocument::Compact));
                            continue;
                        }
                        pendingRecoveryPhrase.clear();

                        QJsonObject verify;
                        verify["accountId"]   = pendingRecoveryAccountId;
                        verify["signature"]   = QString::fromLatin1(signature.toHex());
                        verify["newPassword"] = pendingRecoveryNewPassword;
                        sendSecureRequest(MAGIC_RECOVERY_VERIFY,
                            QJsonDocument(verify).toJson(QJsonDocument::Compact));
                        pendingRecoveryAccountId.clear();
                        pendingRecoveryNewPassword.clear();
                    }
                    continue;
                }
                queueFrame(req.header.magic, plain);            }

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
        if (reconnectArmed_) {
            qDebug() << "Reconnect attempt failed:" << socket->errorString();
            scheduleReconnect();
            return;
        }
        emit serverUnreachable("Failed to connect. Server is unreachable.");
        messageController->processMessage(
            ("Failed to connect. Server unreachable: " + socket->errorString()).toUtf8(),
            MAGIC_ERROR_UNREACHABLE
        );
    });

    connect(socket, &QTcpSocket::disconnected, this, [this]() {
        qDebug() << "Socket disconnected";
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
    socket->connectToHost(host, port);
}

void SocketManager::finishHandshake(const QByteArray& serverEphemeralPub) {
    try {
        secureLayer->deriveSessionKey(serverEphemeralPub);
        sessionReady = true;
    } catch (const std::exception& e) {
        qWarning() << "DH key derivation failed:" << e.what();
        disconnectFromServer();
        return;
    }

    if (!pendingIconBytes.isEmpty())
        emit serverIconUpdated(currentServerId, QString::fromLatin1(pendingIconBytes.toBase64()));
    pendingIconBytes.clear();

    handshakeCompleted = true;
    rxBuffer.clear();

    switch (pendingAction) {
        case PostHandshakeAction::Login:
            if (!pendingUsername.isEmpty() && !pendingPasswordHash.isEmpty())
                sendLogin(pendingUsername, pendingPasswordHash);
            break;

        case PostHandshakeAction::Register:
            if (!pendingUsername.isEmpty() && !pendingPasswordHash.isEmpty())
                sendRegister(pendingUsername, pendingPasswordHash);
            break;

        case PostHandshakeAction::BackupCodeRecovery: {
            QJsonObject obj;
            obj["accountId"]   = pendingBackupAccountId;
            obj["code"]        = pendingBackupCode;
            obj["newPassword"] = pendingBackupNewPassword;
            sendSecureRequest(MAGIC_BACKUP_RECOVERY,
                QJsonDocument(obj).toJson(QJsonDocument::Compact));
            pendingBackupAccountId.clear();
            pendingBackupCode.clear();
            pendingBackupNewPassword.clear();
            break;
        }

        case PostHandshakeAction::SeedPhraseRecovery: {
            QJsonObject obj;
            obj["accountId"] = pendingRecoveryAccountId;
            sendSecureRequest(MAGIC_RECOVERY_REQUEST,
                QJsonDocument(obj).toJson(QJsonDocument::Compact));
            break;
        }

        case PostHandshakeAction::None:
        default:
            qWarning() << "Handshake OK but no pending action.";
            break;
    }

    pendingAction = PostHandshakeAction::None;
    pendingUsername.clear();
    pendingPasswordHash.clear();
}

void SocketManager::onLoginSucceeded() {
    sessionUsername_     = pendingUsername.isEmpty() ? sessionUsername_ : pendingUsername;
    sessionPasswordHash_ = pendingPasswordHash.isEmpty() ? sessionPasswordHash_ : pendingPasswordHash;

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
                    sessionUsername_, sessionPasswordHash_, QString());
}

void SocketManager::disarmReconnect() {
    reconnectArmed_   = false;
    reconnecting_     = false;
    reconnectAttempt_ = 0;
    if (reconnectTimer_) reconnectTimer_->stop();

    // Wiped rather than cleared: this hash is password-equivalent, and clear()
    // leaves the old buffer readable.
    if (!sessionPasswordHash_.isEmpty()) {
        sessionPasswordHash_.detach();
        sodium_memzero(sessionPasswordHash_.data(),
                       static_cast<size_t>(sessionPasswordHash_.size()) * sizeof(QChar));
    }
    sessionPasswordHash_.clear();
    sessionUsername_.clear();
}

void SocketManager::confirmNewServerIdentity(bool trust) {
    if (!trust || pendingServerIdentityKey.isEmpty()) {
        disconnectFromServer();
        pendingServerEphemeralPub.clear();
        pendingServerIdentityKey.clear();
        return;
    }

    trustStore.trust(currentServerId, pendingServerIdentityKey);
    QByteArray serverPub = pendingServerEphemeralPub;
    pendingServerEphemeralPub.clear();
    pendingServerIdentityKey.clear();
    finishHandshake(serverPub);
}

void SocketManager::disconnectFromServer() {
    disarmReconnect();
    teardownSocket();
}

void SocketManager::teardownSocket() {
    loggedIn_ = false;
    if (socket) {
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

void SocketManager::sendLogin(const QString& username, const QString& passwordHash) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["username"] = username;
    obj["password"] = passwordHash;
    sendSecureRequest(MAGIC_LOGIN, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendRegister(const QString& username, const QString& passwordHash) {
    if (!isConnected()) return;

    QStringList mnemonic;
    QByteArray pubKey, privKey;
    // A random salt, sent with the key and stored by the server, so the
    // derivation no longer depends on a username that can change.
    QByteArray recoverySalt(crypto_pwhash_SALTBYTES, 0);
    randombytes_buf(recoverySalt.data(), static_cast<size_t>(recoverySalt.size()));
    try {
        mnemonic = generateMnemonic();
        deriveKeypairFromMnemonic(mnemonic, recoverySalt, pubKey, privKey);
    } catch (const std::exception& e) {
        qWarning() << "Keypair generation failed:" << e.what();
        messageController->processMessage("ERROR: Crypto init failed", MAGIC_ERROR);
        return;
    }

    pendingMnemonic = mnemonic;
    sodium_memzero(privKey.data(), privKey.size());

    QJsonObject obj;
    obj["username"]    = username;
    obj["password"]    = passwordHash;
    obj["recoveryKey"]  = QString::fromLatin1(pubKey.toHex());
    obj["recoverySalt"] = QString::fromLatin1(recoverySalt.toHex());
    obj["inviteCode"]   = pendingInviteCode;
    sendSecureRequest(MAGIC_REGISTER, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendMessage(const Message& msg, const QStringList& attachmentIds) {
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
    wireMsg.setMentionRoles(synapsys::utils::MessageMarkup::mentionedRoles(synapsys::utils::MessageMarkup::body(msg.content())));
    QJsonObject body = wireMsg.toJsonObject();
    if (!attachmentIds.isEmpty()) body["attachments"] = QJsonArray::fromStringList(attachmentIds);
    sendSecureRequest(MAGIC_CHAT_SEND, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

void SocketManager::sendUpdateProfile(
    const QString& userId, const QString& username,
    const QString& currentHash, const QString& newHash,
    const QString& email, const QString& base64Image,
    const std::optional<QString>& bio, const QString& bannerBase64, bool clearBanner,
    const std::optional<QString>& customStatus)
{
    if (!isConnected()) return;
    QJsonObject obj;
    obj["userId"]   = userId;
    obj["username"] = username;
    obj["current"]  = currentHash;
    obj["new"]      = newHash;
    obj["email"]    = email;
    obj["avatar"]   = base64Image;
    // Absent means untouched: the server only writes the bio when the key is there.
    if (bio) obj["bio"] = *bio;
    if (customStatus) obj["customStatus"] = *customStatus;
    if (!bannerBase64.isEmpty()) obj["banner"] = bannerBase64;
    if (clearBanner) obj["clearBanner"] = true;
    sendSecureRequest(MAGIC_UPDATE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendBackupCodeRegenerate(const QString& currentHash) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["current"] = currentHash;
    sendSecureRequest(MAGIC_BACKUP_REGENERATE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendAccountDelete(const QString& currentHash, bool removeMessages, bool removeMetadata) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["current"]        = currentHash;
    obj["removeMessages"] = removeMessages;
    obj["removeMetadata"] = removeMetadata;
    sendSecureRequest(MAGIC_ACCOUNT_DELETE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendRecoveryProvision(const QString& currentHash) {
    if (!isConnected()) return;

    QStringList mnemonic;
    QByteArray pubKey, privKey;
    QByteArray recoverySalt(crypto_pwhash_SALTBYTES, 0);
    randombytes_buf(recoverySalt.data(), static_cast<size_t>(recoverySalt.size()));
    try {
        mnemonic = generateMnemonic();
        deriveKeypairFromMnemonic(mnemonic, recoverySalt, pubKey, privKey);
    } catch (const std::exception& e) {
        qWarning() << "Keypair generation failed:" << e.what();
        messageController->processMessage(
            QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"), MAGIC_RECOVERY_PROVISION_RESPONSE);
        return;
    }

    pendingMnemonic = mnemonic;
    sodium_memzero(privKey.data(), privKey.size());

    QJsonObject obj;
    obj["current"]      = currentHash;
    obj["recoveryKey"]  = QString::fromLatin1(pubKey.toHex());
    obj["recoverySalt"] = QString::fromLatin1(recoverySalt.toHex());
    sendSecureRequest(MAGIC_RECOVERY_PROVISION, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::queueFrame(quint32 magic, const QByteArray& body) {
    pendingFrames_.append({magic, body});

    if (drainScheduled_) return;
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

    while (!pendingFrames_.isEmpty()) {
        const PendingFrame frame = pendingFrames_.takeFirst();
        messageController->processMessage(frame.body, frame.magic);
    }
}

bool SocketManager::isConnected() const {
    return socket && socket->state() == QTcpSocket::ConnectedState;
}

void SocketManager::sendBackupCodeRecovery(
    const QString& accountId,
    const QString& code,
    const QString& newPasswordHash)
{
    pendingBackupAccountId   = accountId;
    pendingBackupCode        = code;
    pendingBackupNewPassword = newPasswordHash;
    connectAndAuthenticate(currentServerId, currentHost, currentPort, PostHandshakeAction::BackupCodeRecovery);}

void SocketManager::sendSeedPhraseRecoveryRequest(
    const QString& accountId,
    const QStringList& phrase,
    const QString& newPasswordHash)
{
    // Nothing is derived yet: the salt arrives with the challenge.
    pendingRecoveryAccountId   = accountId;
    pendingRecoveryNewPassword = newPasswordHash;
    pendingRecoveryPhrase      = phrase;
    connectAndAuthenticate(currentServerId, currentHost, currentPort, PostHandshakeAction::SeedPhraseRecovery);}

void SocketManager::sendUserManagementAction(const QString& action, const QString& userId, const QString& roleId) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["action"] = action;
    obj["userId"] = userId;
    if (!roleId.isEmpty()) obj["roleId"] = roleId;
    sendSecureRequest(MAGIC_USER_MGMT_ACTION, QJsonDocument(obj).toJson(QJsonDocument::Compact));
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
    trustStore.forget(serverId);
}

void SocketManager::sendTypingStatus(const QString& channelId, bool isTyping) {
    if (!isConnected() || !sessionReady) return;
    QJsonObject obj;
    obj["channelId"] = channelId;
    sendSecureRequest(isTyping ? MAGIC_TYPING_START : MAGIC_TYPING_STOP, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::uploadDmPublicKey(const QString& publicKeyHex) {
    if (!isConnected() || !sessionReady) return;
    QJsonObject obj;
    obj["publicKey"] = publicKeyHex;
    sendSecureRequest(MAGIC_DM_KEY_UPLOAD, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::uploadDmIdentityKeys(const QString& dhPublicKeyHex, const QByteArray& signPublicKey) {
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
    sendSecureRequest(MAGIC_DM_KEY_UPLOAD, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::uploadPrekeys(const PrekeyService::SignedPrekey& spk,
                                   const QVector<PrekeyService::OneTimePrekey>& opks) {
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
    sendSecureRequest(MAGIC_PREKEY_UPLOAD, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::requestPrekeyBundle(const QString& userId) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["userId"] = userId;
    sendSecureRequest(MAGIC_PREKEY_BUNDLE_REQUEST, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// SocketManager.cpp
void SocketManager::requestDmIdentity(const QString& userId) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["userId"] = userId;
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

void SocketManager::sendDmMessage(const QString& toUserId, const QByteArray& ciphertext, const QByteArray& nonce,
                                  qint64 timestampMs, const crypto::DmRatchet::Header& header)
{
    if (!isConnected() || !sessionReady) return;
    QJsonObject obj;
    obj["toUserId"]   = toUserId;
    obj["ciphertext"] = QString::fromLatin1(ciphertext.toBase64());
    obj["nonce"]      = QString::fromLatin1(nonce.toBase64());
    obj["timestamp"]  = QString::number(timestampMs);
    obj["ratchetKey"] = QString::fromLatin1(header.ratchetPublicKey.toBase64());
    obj["prevChain"]  = QString::number(header.previousChainLength);
    obj["msgNum"]     = QString::number(header.messageNumber);
    sendSecureRequest(MAGIC_DM_MESSAGE_SEND, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmMailboxPreference(bool enabled) {
    if (!isConnected() || !sessionReady) return;
    QJsonObject obj;
    obj["enabled"] = enabled;
    sendSecureRequest(MAGIC_DM_MAILBOX_PREF_UPDATE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmRequest(const QString& toUserId, const QByteArray& ephemeralPublicKey,
                                   qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool ephemeral) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["toUserId"]           = toUserId;
    obj["ephemeralPublicKey"] = QString::fromLatin1(ephemeralPublicKey.toBase64());
    obj["spkKeyId"]           = QString::number(spkKeyId);
    if (hasOpk) obj["opkKeyId"] = QString::number(opkKeyId);
    obj["ephemeral"]          = ephemeral;
    sendSecureRequest(MAGIC_DM_REQUEST, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmRequestAccept(const QString& toUserId) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["toUserId"] = toUserId;
    sendSecureRequest(MAGIC_DM_REQUEST_ACCEPT, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmRequestReject(const QString& toUserId) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["toUserId"] = toUserId;
    sendSecureRequest(MAGIC_DM_REQUEST_REJECT, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmSessionEnd(const QString& toUserId) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["toUserId"] = toUserId;
    sendSecureRequest(MAGIC_DM_SESSION_END, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmMessageEdit(const QString& toUserId, const QString& messageId,
                                      const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs,
                                      const crypto::DmRatchet::Header& header)
{
    if (!isConnected() || !sessionReady) return;
    QJsonObject obj;
    obj["toUserId"] = toUserId;
    obj["messageId"]  = messageId;
    obj["ciphertext"] = QString::fromLatin1(ciphertext.toBase64());
    obj["nonce"] = QString::fromLatin1(nonce.toBase64());
    obj["timestamp"] = QString::number(timestampMs);
    obj["ratchetKey"] = QString::fromLatin1(header.ratchetPublicKey.toBase64());
    obj["prevChain"]  = QString::number(header.previousChainLength);
    obj["msgNum"]     = QString::number(header.messageNumber);
    sendSecureRequest(MAGIC_DM_MESSAGE_EDIT, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendDmMessageDelete(const QString& toUserId, const QString& messageId) {
    if (!isConnected()) return;
    QJsonObject obj;
    obj["toUserId"] = toUserId;
    obj["messageId"]  = messageId;
    sendSecureRequest(MAGIC_DM_MESSAGE_DELETE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}