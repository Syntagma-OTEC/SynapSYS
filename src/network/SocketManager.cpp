#include "SocketManager.h"
#include "src/utils/MessageMarkup.h"

#include <QJsonArray>

#include <QFutureWatcher>
#include <QScopeGuard>
#include <QtConcurrent/QtConcurrentRun>
#include <QApplication>

#include "src/model/Message.h"
#include "src/utils/NCCrypt.h"

#include "src/utils/Bip39.h"
#include "src/utils/LoginCredential.h"
#include "src/network/KnownAccounts.h"
#include "src/network/LocalVault.h"
#include "src/utils/TextSanitize.h"
#include <QDebug>
#include <memory>
#include <sodium.h>

using synapsys::model::Message;
using synapsys::network::SocketManager;
using namespace synapsys::crypto;

namespace {
    /** @brief Overwrites a string that held a secret, then empties it. */
    void wipe(QString& secret) {
        if (!secret.isEmpty()) {
            secret.detach();
            sodium_memzero(secret.data(), static_cast<size_t>(secret.size()) * sizeof(QChar));
        }
        secret.clear();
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
            emit registrationComplete(user, accountId, pendingBackupCodes_, pendingMnemonic);
            wipePendingBackupCodes();
            pendingMnemonic.clear();
        }
    );
    connect(messageController, &MessageController::registerFailed, this,
            [this](const QString&) { wipePendingBackupCodes(); pendingMnemonic.clear(); });

    connect(messageController, &MessageController::recoveryProvisionAccepted, this,
        [this]() {
            emit recoveryProvisioned(pendingBackupCodes_, pendingMnemonic);
            wipePendingBackupCodes();
            pendingMnemonic.clear();
        }
    );
    connect(messageController, &MessageController::recoveryProvisionFailed, this,
            [this](const QString&) { wipePendingBackupCodes(); pendingMnemonic.clear(); });

    connect(messageController, &MessageController::backupCodeRegenerationAccepted, this,
        [this]() {
            emit backupCodesIssued(pendingBackupCodes_);
            wipePendingBackupCodes();
        }
    );
    connect(messageController, &MessageController::backupCodeRegenerationFailed, this,
            [this](const QString&) { wipePendingBackupCodes(); });

    connect(messageController, &MessageController::loginSuccessful, this,
            [this](const User&) { onLoginSucceeded(); });
    connect(messageController, &MessageController::loginFailed, this,
            [this](const QString&) { wipe(pendingCredential_); pendingLoginSalt_.clear(); });

    // A password changed in this session is what a retry logs back in with.
    connect(messageController, &MessageController::updateSuccessful, this, [this](const User&) {
        if (pendingNewCredential_.isEmpty()) return;

        // Not kept where a retry resumes instead: the session's chain of
        // resume tokens outlasts its own password change.
        wipe(sessionPasswordHash_);
        if (sessionResumeToken_.isEmpty()) sessionPasswordHash_ = pendingNewCredential_;
        else wipe(pendingNewCredential_);
        pendingNewCredential_.clear();
    });
    connect(messageController, &MessageController::updateFailed, this,
            [this](const QString&) { wipe(pendingNewCredential_); });

    connect(messageController, &MessageController::forcedDisconnectReceived, this,
        [this](const QString& reasonCode) {
            // Only the server's own verdicts: forcedDisconnectReceived also carries
            // local errors raised while a retry is in flight.
            if (reasonCode == QLatin1String("KICKED_BY_ADMIN") ||
                reasonCode == QLatin1String("BANNED_BY_ADMIN") ||
                reasonCode == QLatin1String("ACCOUNT_DELETED") ||
                reasonCode == QLatin1String("PASSWORD_CHANGED") ||
                reasonCode == QLatin1String("SESSION_REVOKED")) {
                disarmReconnect();
                endedByServer_ = true;
            }
        }
    );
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
    wipe(pendingPassword_);
    wipe(pendingCredential_);
    pendingPassword_    = password;
    pendingCredential_  = credential;
    pendingResumeToken_ = resumeToken;
    pendingByPassword_  = false;
    pendingLoginSalt_.clear();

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

        if (!keyAgreed_) {
            // Before the identity is checked the peer is nobody in particular,
            // and what it may make this side hold is bounded: the answer to
            // the handshake is well under this, and anything larger is not one.
            if (rxBuffer.size() > kMaxPreKeyBytes) {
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

                if (obj.value("type").toString() == "HANDSHAKE_OK" && obj.contains("pubkey")) {
                    // Who the server is comes inside the session, so all
                    // that is here is the version and its ephemeral key. The
                    // version is in the transcript the server signs, so a
                    // relay cannot announce an older protocol on its behalf.
                    const int proto = obj.value("proto").toInt(-1);
                    if (proto != static_cast<int>(kProtocolVersion)) {
                        qWarning() << "Server speaks protocol" << proto << "; this client speaks" << kProtocolVersion;
                        emit serverUnreachable(tr("The server speaks a different protocol version. Refusing to connect."));
                        disconnectFromServer();
                        return;
                    }

                    const QByteArray serverPub = QByteArray::fromBase64(obj.value("pubkey").toString().toLatin1());
                    try {
                        secureLayer->deriveSessionKey(serverPub);
                    } catch (const std::exception& e) {
                        qWarning() << "DH key derivation failed:" << e.what();
                        disconnectFromServer();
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
                    const QJsonObject login = QJsonDocument::fromJson(plain).object();
                    const bool success = login.value("status").toString() == QLatin1String("success");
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
                    wipe(recoveryCredential_);
                    if (success && pendingByPassword_ && login.value("recoveryUnset").toBool()
                        && !User::fromJsonObject(login.value("user").toObject()).mustChangePassword()) {
                        recoveryCredential_ = pendingCredential_;
                    }

                    // The salt the session derives its credential with, for
                    // the password checks made later. A remembered login or a
                    // retry never asked for it.
                    const QString salt = login.value("loginSalt").toString();
                    if (success && synapsys::auth::isLoginSalt(salt))
                        pendingLoginSalt_ = salt.toLower();

                    // What the next login resumes with. Anything not shaped
                    // like a token is not kept, and the login goes on without.
                    const QString token = login.value("resumeToken").toString();
                    if (success && synapsys::auth::isResumeToken(token)) {
                        wipe(issuedResumeToken_);
                        issuedResumeToken_ = token;
                    }
                }

                if (req.header.magic == MAGIC_RECOVERY_CHALLENGE) {
                    // Only the one answer to a recovery this client asked for
                    // on this connection. Anything else would have the phrase
                    // derived (slow, and on this thread) and a signature made
                    // over whatever the server chose, for nobody's request.
                    if (!awaitingRecoveryChallenge_ || pendingRecoveryPhrase.isEmpty()) {
                        qWarning() << "Ignoring a recovery challenge nobody asked for";
                        continue;
                    }

                    awaitingRecoveryChallenge_ = false;
                    QJsonDocument doc = QJsonDocument::fromJson(plain);
                    if (doc.isObject() && doc.object().contains("challenge")) {
                        QByteArray challenge = QByteArray::fromHex(
                            doc.object()["challenge"].toString().toLatin1()
                        );
                        const QByteArray salt = QByteArray::fromHex(doc.object()["salt"].toString().toLatin1());

                        // Derived here, from the phrase and the salt the server
                        // holds for this account, and discarded straight after.
                        // What is signed names this server, the account and
                        // the credential being set, under a domain of its own.
                        QByteArray signature;
                        QString newSalt, newCredential;
                        try {
                            newSalt = synapsys::auth::newLoginSalt();
                            newCredential = synapsys::auth::loginCredential(pendingRecoveryNewPassword, newSalt, currentServerIdentityKey());
                            QByteArray pubKey, privKey;
                            deriveKeypairFromMnemonic(pendingRecoveryPhrase, salt, pubKey, privKey);
                            signature = signChallenge(synapsys::auth::recoveryMessage(currentServerIdentityKey(), pendingRecoveryAccountId,
                                                                                      challenge, newSalt, newCredential),
                                                      privKey);
                            sodium_memzero(privKey.data(), privKey.size());
                        } catch (const std::exception& e) {
                            qWarning() << "Challenge signing failed:" << e.what();
                            pendingRecoveryPhrase.clear();
                            wipe(pendingRecoveryNewPassword);
                            QJsonObject err;
                            err["error"] = "Signing failed";
                            queueFrame(MAGIC_RECOVERY_RESPONSE, QJsonDocument(err).toJson(QJsonDocument::Compact));
                            continue;
                        }

                        pendingRecoveryPhrase.clear();
                        wipe(pendingRecoveryNewPassword);

                        QJsonObject verify;
                        verify["accountId"]   = pendingRecoveryAccountId;
                        verify["signature"]   = QString::fromLatin1(signature.toHex());
                        verify["newPassword"] = newCredential;
                        verify["newSalt"]     = newSalt;
                        sendSecureRequest(MAGIC_RECOVERY_VERIFY,
                            QJsonDocument(verify).toJson(QJsonDocument::Compact));
                        wipe(newCredential);
                        pendingRecoveryAccountId.clear();
                    }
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
        abandonIdentityQuestion();

        if (reconnectArmed_) {
            qDebug() << "Reconnect attempt failed:" << socket->errorString();
            scheduleReconnect();
            return;
        }

        // The server ending the session closes it too; that was said already, and is no unreachable server.
        if (endedByServer_) return;

        emit serverUnreachable("Failed to connect. Server is unreachable.");
        messageController->processMessage(
            ("Failed to connect. Server unreachable: " + socket->errorString()).toUtf8(),
            MAGIC_ERROR_UNREACHABLE
        );
    });

    connect(socket, &QTcpSocket::disconnected, this, [this]() {
        qDebug() << "Socket disconnected";
        abandonIdentityQuestion();
        emit connectionEnded();

        // What came before the drop is handled before it, in the order it came:
        // a frame that says why the server is closing is not lost to the
        // teardown that follows. Not from inside a drain already waiting on
        // the user; that one ends with the connection's frames dropped.
        if (!draining_) drainPendingFrames();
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
    socket->connectToHost(host, port);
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

    // Checked as signed, shown cleaned: one line, nothing invisible, short
    // enough that it cannot pose as the fingerprint or the question around it.
    const QString shownName = synapsys::text::serverName(serverName);

    if (!trustStore.hasPinnedKey(currentServerId)) {
        pendingServerIdentityKey  = identityKey;
        pendingServerName         = shownName;
        emit newServerIdentityDiscovered(currentServerId, shownName, ServerTrustStore::fingerprint(identityKey));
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

    if (!pendingIconBytes.isEmpty())
        emit serverIconUpdated(currentServerId, QString::fromLatin1(pendingIconBytes.toBase64()));
    pendingIconBytes.clear();

    handshakeCompleted = true;
    rxBuffer.clear();

    switch (pendingAction) {
        case PostHandshakeAction::Login:
            if (pendingUsername.isEmpty()) break;
            if (!pendingResumeToken_.isEmpty()) {
                // Remembered, or a retry, on a server that hands out tokens:
                // no password and no credential, and nothing to derive.
                sendSecureRequest(MAGIC_LOGIN_RESUME,
                                  QJsonDocument(QJsonObject{{"token", pendingResumeToken_}}).toJson(QJsonDocument::Compact));
                wipe(pendingResumeToken_);
            } else if (!pendingCredential_.isEmpty()) {
                // Remembered, or a retry: derived before, for this server.
                sendLogin(pendingUsername, pendingCredential_);
            } else if (!pendingPassword_.isEmpty()) {
                // Only now, with the server's identity proved, is there a
                // key to bind the credential to. The salt comes first.
                QJsonObject ask;
                ask["username"] = pendingUsername;
                sendSecureRequest(MAGIC_LOGIN_SALT, QJsonDocument(ask).toJson(QJsonDocument::Compact));
            }
            break;

        case PostHandshakeAction::Register:
            if (!pendingUsername.isEmpty() && !pendingPassword_.isEmpty())
                sendRegister(pendingUsername, pendingPassword_);
            wipe(pendingPassword_);
            break;

        case PostHandshakeAction::BackupCodeRecovery: {
            QJsonObject obj;
            obj["accountId"] = pendingBackupAccountId;
            try {
                // The code stays here; the server is sent its verifier.
                const QString verifier = synapsys::auth::backupCodeVerifier(pendingBackupCode);
                if (verifier.isEmpty()) {
                    // Not a code at all: refused here, as the server would refuse it.
                    queueFrame(MAGIC_BACKUP_RECOVERY_RESPONSE, QByteArrayLiteral("{\"error\":\"INVALID_CODE\"}"));
                    pendingBackupAccountId.clear();
                    wipe(pendingBackupCode);
                    wipe(pendingBackupNewPassword);
                    break;
                }

                obj["verifier"] = verifier;
                const QString newSalt = synapsys::auth::newLoginSalt();
                obj["newPassword"] = synapsys::auth::loginCredential(pendingBackupNewPassword, newSalt, currentServerIdentityKey());
                obj["newSalt"]     = newSalt;
            } catch (const std::exception& e) {
                qWarning() << "Backup-code recovery could not be prepared:" << e.what();
                obj = QJsonObject();
            }

            if (!obj.isEmpty())
                sendSecureRequest(MAGIC_BACKUP_RECOVERY, QJsonDocument(obj).toJson(QJsonDocument::Compact));
            else
                queueFrame(MAGIC_BACKUP_RECOVERY_RESPONSE, QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"));

            pendingBackupAccountId.clear();
            wipe(pendingBackupCode);
            wipe(pendingBackupNewPassword);
            break;
        }

        case PostHandshakeAction::SeedPhraseRecovery: {
            awaitingRecoveryChallenge_ = !pendingRecoveryPhrase.isEmpty();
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

    // The name and the credential stay until the login is answered: the
    // salt round trip comes first, and the session keeps both for a retry.
}

void SocketManager::onLoginSalt(const QByteArray& plain) {
    const QJsonObject answer = QJsonDocument::fromJson(plain).object();
    const QString salt = answer.value("salt").toString().toLower();
    auto fail = [this](const QString& code) {
        wipe(pendingPassword_);
        QJsonObject err;
        err["error"] = code;
        queueFrame(MAGIC_LOGIN_RESPONSE, QJsonDocument(err).toJson(QJsonDocument::Compact));
    };

    if (pendingPassword_.isEmpty() || pendingUsername.isEmpty()) { wipe(pendingPassword_); return; }
    if (!synapsys::auth::isLoginSalt(salt)) return fail(answer.value("error").toString(QStringLiteral("SERVER_ERROR")));

    const QByteArray identity = currentServerIdentityKey();
    QJsonObject login;
    login["username"] = pendingUsername;
    try {
        pendingCredential_ = synapsys::auth::loginCredential(pendingPassword_, salt, identity);
    } catch (const std::exception& e) {
        qWarning() << "The login credential could not be derived:" << e.what();
        return fail(QStringLiteral("SERVER_ERROR"));
    }

    login["password"] = pendingCredential_;
    // A token to log back in with, instead of keeping the credential for it.
    login["resume"] = true;
    pendingByPassword_ = true;
    wipe(pendingPassword_);
    sendSecureRequest(MAGIC_LOGIN, QJsonDocument(login).toJson(QJsonDocument::Compact));
}

void SocketManager::wipePendingBackupCodes() {
    for (QString& code : pendingBackupCodes_) wipe(code);
    pendingBackupCodes_.clear();
}

void SocketManager::wipePendingSecrets() {
    wipe(pendingPassword_);
    wipe(pendingCredential_);
    wipe(pendingResumeToken_);
    wipe(issuedResumeToken_);
    wipe(pendingNewCredential_);
    wipe(pendingBackupCode);
    wipe(pendingBackupNewPassword);
    wipe(pendingRecoveryNewPassword);
    wipe(recoveryCredential_);
    pendingRecoveryPhrase.clear();
    wipePendingBackupCodes();
}

bool SocketManager::acceptLoginAccount(const QJsonObject& login) {
    const QJsonObject user = login.value("user").toObject();
    const QString accountId = user.value("accountId").toString();
    const QString userId = user.value("userId").toString();
    const QString username = user.value("username").toString();

    // One not shaped like an account is MessageController's to refuse.
    if (!LocalVault::isAccountId(accountId) || userId.isEmpty() || username.isEmpty()) return true;

    const QString tag = LocalVault::serverTag(currentServerIdentityKey());
    if (KnownAccounts::check(tag, userId, username, accountId) != KnownAccounts::Verdict::Changed) {
        KnownAccounts::remember(tag, userId, username, accountId);
        return true;
    }

    // The server says this user is another account than it said before.
    // Going on would open a fresh vault under the new id, with a new DM
    // identity and no verified contacts, and take whatever keys it hands
    // out for them on trust. Refused, and said why.
    qWarning() << "The server names another account for this user than it did before; not logging in.";
    lastLoginRefusalPasses_ = false;
    if (reconnecting_) onReconnectLoginFailed(QStringLiteral("ACCOUNT_CHANGED"));
    else disconnectFromServer();

    queueFrame(MAGIC_LOGIN_RESPONSE, QByteArrayLiteral("{\"status\":\"error\",\"error\":\"ACCOUNT_CHANGED\"}"));
    return false;
}

bool SocketManager::provisionRecoveryIfDue() {
    if (recoveryCredential_.isEmpty()) return false;

    // Taken, so it is asked for once and not held after.
    QString credential = recoveryCredential_;
    recoveryCredential_.clear();
    const bool sent = isConnected() && sessionReady;
    if (sent) sendRecoveryProvision(credential);
    wipe(credential);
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

void SocketManager::onLoginSucceeded() {
    if (!pendingUsername.isEmpty()) sessionUsername_ = pendingUsername;

    if (!pendingCredential_.isEmpty()) {
        wipe(sessionPasswordHash_);
        sessionPasswordHash_ = pendingCredential_;
        pendingCredential_.clear();
    }

    // A retry resumes with the token the login handed out, so the credential,
    // a password equivalent, is not held for it.
    if (!issuedResumeToken_.isEmpty()) {
        wipe(sessionResumeToken_);
        sessionResumeToken_ = issuedResumeToken_;
        issuedResumeToken_.clear();
        wipe(sessionPasswordHash_);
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
}

bool SocketManager::refusalPasses(const QString& error) {
    // A busy server, an address that waits, or an old connection still
    // counted among the account's sessions.
    return error == QLatin1String("SERVER_BUSY") || error == QLatin1String("TOO_MANY_ATTEMPTS")
        || error == QLatin1String("TOO_MANY_SESSIONS");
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
    wipe(sessionPasswordHash_);
    wipe(sessionResumeToken_);
    sessionUsername_.clear();
    sessionLoginSalt_.clear();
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
    finishHandshake();
    return true;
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

    // Whatever was waiting on this connection will not be answered on it.
    wipePendingSecrets();
    abandonIdentityQuestion();
    awaitingRecoveryChallenge_ = false;

    // Whatever the old connection sent and nobody has handled yet is its own,
    // and is not handed on once it has ended.
    ++connectionGeneration_;
    pendingFrames_.clear();
    pendingFrameBytes_ = 0;

    if (socket) {
        emit connectionEnded();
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

void SocketManager::sendLogin(const QString& username, const QString& credential) {
    if (!isConnected()) return;

    QJsonObject obj;
    obj["username"] = username;
    obj["password"] = credential;
    obj["resume"]   = true;
    sendSecureRequest(MAGIC_LOGIN, QJsonDocument(obj).toJson(QJsonDocument::Compact));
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
            wipe(p.credential);
            for (QString& code : p.codes) wipe(code);
            p.codes.clear();
            p.mnemonic.clear();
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
        pendingMnemonic = p.mnemonic;

        QJsonObject obj;
        obj["username"]    = username;
        obj["password"]    = p.credential;
        obj["salt"]        = p.loginSalt;
        obj["verifiers"]   = p.verifiers;
        obj["recoveryKey"]  = QString::fromLatin1(p.recoveryKey.toHex());
        obj["recoverySalt"] = QString::fromLatin1(p.recoverySalt.toHex());
        obj["inviteCode"]   = pendingInviteCode;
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
        wipe(*secret);
        return p;
    }));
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
    const std::optional<QString>& customStatus, const std::optional<QString>& displayName)
{
    if (!isConnected()) return;

    // Kept until the server says yes: then it is what a retry logs in with.
    if (!newHash.isEmpty()) {
        wipe(pendingNewCredential_);
        pendingNewCredential_ = newHash;
    }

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
    if (displayName) obj["displayName"] = *displayName;
    if (!bannerBase64.isEmpty()) obj["banner"] = bannerBase64;
    if (clearBanner) obj["clearBanner"] = true;
    sendSecureRequest(MAGIC_UPDATE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void SocketManager::sendBackupCodeRegenerate(const QString& currentHash) {
    if (!isConnected()) return;

    QJsonObject obj;
    obj["current"] = currentHash;
    try {
        wipePendingBackupCodes();
        pendingBackupCodes_ = synapsys::auth::newBackupCodes();
        obj["verifiers"] = verifiersOf(pendingBackupCodes_);
    } catch (const std::exception& e) {
        qWarning() << "Backup codes could not be made:" << e.what();
        wipePendingBackupCodes();
        messageController->processMessage(
            QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"), MAGIC_BACKUP_REGENERATE_RESPONSE);
        return;
    }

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
    QJsonArray verifiers;
    try {
        mnemonic = generateMnemonic();
        deriveKeypairFromMnemonic(mnemonic, recoverySalt, pubKey, privKey);
        wipePendingBackupCodes();
        pendingBackupCodes_ = synapsys::auth::newBackupCodes();
        verifiers = verifiersOf(pendingBackupCodes_);
    } catch (const std::exception& e) {
        qWarning() << "Keypair generation failed:" << e.what();
        sodium_memzero(privKey.data(), static_cast<size_t>(privKey.size()));
        wipePendingBackupCodes();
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
    obj["verifiers"]    = verifiers;
    sendSecureRequest(MAGIC_RECOVERY_PROVISION, QJsonDocument(obj).toJson(QJsonDocument::Compact));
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

void SocketManager::drainPendingFrames() {
    drainScheduled_ = false;

    // A handler can open a modal, whose event loop delivers the next drain. The
    // outer call keeps the queue and picks up whatever arrives meanwhile.
    if (draining_) return;
    draining_ = true;
    const QScopeGuard resetDraining([this] { draining_ = false; });

    while (!pendingFrames_.isEmpty()) {
        const PendingFrame frame = pendingFrames_.takeFirst();
        pendingFrameBytes_ -= frame.body.size();

        // Left from a connection that has ended while a handler waited.
        if (frame.generation != connectionGeneration_) continue;
        messageController->processMessage(frame.body, frame.magic);
    }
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

void SocketManager::sendPresence(const QJsonObject& fields) {
    if (!isConnected() || !sessionReady) return;
    sendSecureRequest(MAGIC_PRESENCE_SET, QJsonDocument(fields).toJson(QJsonDocument::Compact));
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
