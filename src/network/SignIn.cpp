/**
 * @file SignIn.cpp
 * @brief Sign-in on the socket's session: salt and login, registration, the two recoveries, and what a retry logs back in with.
 * @author SashexSRB
 */
#include "SignIn.h"

#include "SocketManager.h"
#include "src/crypto/Bip39.h"
#include "src/crypto/SecretWipe.h"
#include "src/prefs/LoginHints.h"
#include "src/shared/LoginCredential.h"
#include "src/store/KnownAccounts.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"

#include <QDebug>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QtConcurrent/QtConcurrentRun>

#include <memory>
#include <sodium.h>

namespace synapsys::network {

using namespace synapsys::crypto;

SignIn::SignIn(SocketManager& socket, controller::MessageController* messages)
    : socket_(socket), messages_(messages)
{
    connect(messages_, &controller::MessageController::loginFailed, this, [this](const QString&) {
        wipeOwned(pendingCredential_);
        wipeOwned(pendingLegacyCredential_);
        pendingLoginSalt_.clear();
    });

    // A password changed in this session is what a retry logs back in with.
    connect(messages_, &controller::MessageController::updateSuccessful, this, [this](const User&) {
        if (pendingNewCredential_.isEmpty()) return;

        // Not kept where a retry resumes instead: the session's chain of
        // resume tokens outlasts its own password change.
        wipeOwned(sessionPasswordHash_);
        wipeOwned(sessionLegacyCredential_);  // A new password has no credential from before protocol 53.
        if (sessionResumeToken_.isEmpty()) sessionPasswordHash_ = pendingNewCredential_;
        else wipeOwned(pendingNewCredential_);
        pendingNewCredential_.clear();
    });
    connect(messages_, &controller::MessageController::updateFailed, this, [this](const QString&) { wipeOwned(pendingNewCredential_); });
}

void SignIn::begin(const QString& username, const QString& password, const QString& credential, const QString& inviteCode,
                   const QString& resumeToken) {
    pendingInviteCode   = inviteCode;
    pendingUsername     = username;
    wipeOwned(pendingPassword_);
    wipeOwned(pendingCredential_);
    wipeOwned(pendingLegacyCredential_);
    pendingPassword_    = password;
    pendingCredential_  = credential;
    pendingResumeToken_ = resumeToken;
    pendingByPassword_  = false;
    pendingLoginSalt_.clear();
}

bool SignIn::afterHandshake(PostHandshakeAction action) {
    switch (action) {
        case PostHandshakeAction::Login:
            if (pendingUsername.isEmpty()) return false;
            if (!pendingResumeToken_.isEmpty()) {
                // Remembered, or a retry, on a server that hands out tokens:
                // no password and no credential, and nothing to derive.
                socket_.awaitedAnswers_.insert(Magic::LoginResponse);
                socket_.sendSecureRequest(Magic::LoginResume,
                                          QJsonDocument(QJsonObject{{"token", pendingResumeToken_}}).toJson(QJsonDocument::Compact));
                wipeOwned(pendingResumeToken_);
                return true;
            }
            if (pendingCredential_.isEmpty() && pendingPassword_.isEmpty()) return false;

            // Only now, with the server's identity proved, is there a key to
            // bind the credential to. The salt comes first, with any proof of
            // work the server asks for, even for a credential derived before.
            askLoginSalt();
            return true;

        case PostHandshakeAction::Register:
            if (!pendingUsername.isEmpty() && !pendingPassword_.isEmpty()) sendRegister(pendingUsername, pendingPassword_);
            wipeOwned(pendingPassword_);
            return true;

        case PostHandshakeAction::BackupCodeRecovery:
            prepareBackupCodeRecovery();
            return true;

        case PostHandshakeAction::SeedPhraseRecovery: {
            awaitingRecoveryChallenge_ = !pendingRecoveryPhrase.isEmpty();
            socket_.awaitedAnswers_.insert(Magic::RecoveryResponse);
            socket_.sendSecureRequest(Magic::RecoveryRequest,
                                      QJsonDocument(QJsonObject{ { "accountId", pendingRecoveryAccountId } }).toJson(QJsonDocument::Compact));
            return true;
        }

        default:
            return false;
    }
}

SignIn::Next SignIn::onLoginAnswer(const QJsonObject& login, bool success) {
    // Logins are crowded and this one carried no proof of work: the
    // salt again, which asks for one, and the same login with it.
    if (!success && login.value("error").toString() == QLatin1String("POW_REQUIRED")
        && !pendingCredential_.isEmpty() && powRetries_ < 2) {
        ++powRetries_;
        askLoginSalt();
        return Next::Skip;
    }
    powRetries_ = 0;
    lastLoginRefusalPasses_ = !success && refusalPasses(login.value("error").toString());

    // A retry the server refused is SocketManager's to deal with:
    // the user is in the middle of a session, not at the login form.
    if (!success && socket_.reconnecting_) {
        socket_.onReconnectLoginFailed(login.value("error").toString());
        return Next::Stop;
    }

    // The account this server names for the user has to be
    // the one it named before; refused, the connection is gone.
    if (success && !acceptLoginAccount(login)) return Next::Stop;

    // What the answer says of recovery and the account's code.
    socket_.account_.onLoginAnswer(login, success);
    if (!success) return Next::Go;

    // The salt the session derives its credential with, for
    // the password checks made later. A remembered login or a
    // retry never asked for it.
    const QString salt = login.value("loginSalt").toString();
    if (synapsys::auth::isLoginSalt(salt)) pendingLoginSalt_ = salt.toLower();

    // What this device keeps about logging in to the account: the
    // cookie it was handed, and whether the account still keeps a
    // password or code from before protocol 53. Nothing after an
    // erase by the Apoptosis Code: that device is to look new.
    sessionLegacy_ = login.value("legacyCredential").toBool();
    const QString username = pendingUsername.isEmpty() ? sessionUsername_ : pendingUsername;
    const QByteArray server = socket_.currentServerIdentityKey();
    auth::LoginHints hints = auth::LoginHints::load(server, username);
    hints.modern = !sessionLegacy_;
    const QString cookie = login.value("knownDevice").toString();
    if (!cookie.isEmpty()) hints.device = cookie;
    if (login.value("localPurge").toInt() != 0) auth::LoginHints::forget(server, username);
    else hints.save(server, username);
    if (!sessionLegacy_) wipeOwned(pendingLegacyCredential_);

    // What the next login resumes with. Anything not shaped
    // like a token is not kept, and the login goes on without.
    const QString token = login.value("resumeToken").toString();
    if (synapsys::auth::isResumeToken(token)) {
        wipeOwned(issuedResumeToken_);
        issuedResumeToken_ = token;
    }
    return Next::Go;
}

void SignIn::onRecoveryChallenge(const QByteArray& plain) {
    // Only the one answer to a recovery this client asked for
    // on this connection. Anything else would have the phrase
    // derived (slow, if on a worker) and a signature made
    // over whatever the server chose, for nobody's request.
    if (!awaitingRecoveryChallenge_ || pendingRecoveryPhrase.isEmpty()) {
        qWarning() << "Ignoring a recovery challenge nobody asked for";
        return;
    }

    awaitingRecoveryChallenge_ = false;
    const QJsonDocument doc = QJsonDocument::fromJson(plain);
    if (doc.isObject() && doc.object().contains("challenge")) answerRecoveryChallenge(doc.object());
}

void SignIn::onLoginSucceeded() {
    if (!pendingUsername.isEmpty()) sessionUsername_ = pendingUsername;

    if (!pendingCredential_.isEmpty()) {
        socket_.account_.keepLoginCredential(pendingCredential_);

        wipeOwned(sessionPasswordHash_);
        wipeOwned(sessionLegacyCredential_);
        sessionPasswordHash_ = pendingCredential_;
        sessionLegacyCredential_ = pendingLegacyCredential_;
        pendingCredential_.clear();
        pendingLegacyCredential_.clear();
    }

    // A retry resumes with the token the login handed out, so the credential,
    // a password equivalent, is not held for it.
    if (!issuedResumeToken_.isEmpty()) {
        wipeOwned(sessionResumeToken_);
        sessionResumeToken_ = issuedResumeToken_;
        issuedResumeToken_.clear();
        wipeOwned(sessionPasswordHash_);
        wipeOwned(sessionLegacyCredential_);
    }

    if (!pendingLoginSalt_.isEmpty()) sessionLoginSalt_ = pendingLoginSalt_;
    pendingLoginSalt_.clear();
    pendingUsername.clear();
}

void SignIn::logBackIn() {
    socket_.beginConnection(socket_.currentServerId, socket_.currentHost, socket_.currentPort, PostHandshakeAction::Login,
                            sessionUsername_, QString(), sessionPasswordHash_, QString(), sessionResumeToken_);
    if (!sessionPasswordHash_.isEmpty()) pendingLegacyCredential_ = sessionLegacyCredential_;
}

void SignIn::forgetSession() {
    // Wiped rather than cleared: the credential is password-equivalent on
    // this server, and clear() leaves the old buffer readable.
    wipeOwned(sessionPasswordHash_);
    wipeOwned(sessionLegacyCredential_);
    wipeOwned(sessionResumeToken_);
    sessionUsername_.clear();
    sessionLoginSalt_.clear();
}

void SignIn::wipe() {
    wipeOwned(pendingPassword_);
    wipeOwned(pendingCredential_);
    wipeOwned(pendingLegacyCredential_);
    wipeOwned(pendingResumeToken_);
    wipeOwned(issuedResumeToken_);
    wipeOwned(pendingNewCredential_);
    wipeOwned(pendingBackupCode);
    wipeOwned(pendingBackupNewPassword);
    wipeOwned(pendingRecoveryNewPassword);
    wipeOwned(pendingRecoveryPhrase);
}

void SignIn::askLoginSalt() {
    // The cookie this device was handed for the account, if any: such a device
    // is never asked for a proof of work.
    QJsonObject ask;
    ask["username"] = pendingUsername;
    const auth::LoginHints hints = auth::LoginHints::load(socket_.currentServerIdentityKey(), pendingUsername);
    if (!hints.device.isEmpty()) ask["device"] = hints.device;
    socket_.sendSecureRequest(Magic::LoginSalt, QJsonDocument(ask).toJson(QJsonDocument::Compact));
}

void SignIn::onLoginSalt(const QByteArray& plain) {
    const QJsonObject answer = QJsonDocument::fromJson(plain).object();
    const QString salt = answer.value("salt").toString().toLower();
    auto fail = [this](const QString& code) {
        wipeOwned(pendingPassword_);
        QJsonObject err;
        err["error"] = code;
        socket_.queueFrame(Magic::LoginResponse, QJsonDocument(err).toJson(QJsonDocument::Compact));
    };

    if ((pendingPassword_.isEmpty() && pendingCredential_.isEmpty()) || pendingUsername.isEmpty()) { wipeOwned(pendingPassword_); return; }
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
    const QByteArray identity = socket_.currentServerIdentityKey();
    const quint64 generation = socket_.connectionGeneration_;
    const auth::LoginHints hints = auth::LoginHints::load(identity, pendingUsername);
    const bool typed = !pendingPassword_.isEmpty();
    auto secret = std::make_shared<QString>(pendingPassword_.constData(), pendingPassword_.size());
    wipeOwned(pendingPassword_);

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
        if (generation != socket_.connectionGeneration_ || !socket_.canSend() || pendingUsername.isEmpty()) {
            wipeOwned(derived.credential);
            wipeOwned(derived.legacy);
            return;
        }
        if (typed) {
            wipeOwned(pendingCredential_);
            wipeOwned(pendingLegacyCredential_);
            pendingCredential_ = derived.credential;
            pendingLegacyCredential_ = derived.legacy;
            wipeOwned(derived.credential);
            wipeOwned(derived.legacy);
        }
        if (pendingCredential_.isEmpty()) {
            QJsonObject err;
            err["error"] = QStringLiteral("SERVER_ERROR");
            socket_.queueFrame(Magic::LoginResponse, QJsonDocument(err).toJson(QJsonDocument::Compact));
            return;
        }

        QJsonObject login;
        login["username"] = pendingUsername;
        login["password"] = pendingCredential_;
        if (!pendingLegacyCredential_.isEmpty()) login["legacy"] = pendingLegacyCredential_;
        // A token to log back in with, instead of keeping the credential for it.
        login["resume"] = true;
        const auth::LoginHints hints = auth::LoginHints::load(socket_.currentServerIdentityKey(), pendingUsername);
        if (!hints.device.isEmpty()) login["device"] = hints.device;
        if (!derived.nonce.isEmpty()) login["pow"] = QString::fromLatin1(derived.nonce.toBase64());

        socket_.account_.addFirstLoginCode(login);
        // A retry after a proof of work is still the login the password was typed for.
        pendingByPassword_ = pendingByPassword_ || typed;
        socket_.awaitedAnswers_.insert(Magic::LoginResponse);
        socket_.sendSecureRequest(Magic::Login, QJsonDocument(login).toJson(QJsonDocument::Compact));
    });
    watcher->setFuture(QtConcurrent::run([secret, salt, identity, legacy = !hints.modern, challenge, bits] {
        Derived out;
        if (!secret->isEmpty()) {
            try {
                out.credential = synapsys::auth::loginCredential(*secret, salt, identity);
                if (legacy) out.legacy = synapsys::auth::legacyLoginCredential(*secret, salt, identity);
            } catch (const std::exception& e) {
                qWarning() << "The login credential could not be derived:" << e.what();
                wipeOwned(out.credential);
                wipeOwned(out.legacy);
            }
        }
        wipeOwned(*secret);
        if (bits > 0) out.nonce = synapsys::auth::solvePow(challenge, bits);
        return out;
    }));
}

void SignIn::prepareBackupCodeRecovery() {
    // Taken from the members, so they are held nowhere once the worker is done.
    const QString accountId = pendingBackupAccountId;
    auto code = std::make_shared<QString>(pendingBackupCode.constData(), pendingBackupCode.size());
    auto newPassword = std::make_shared<QString>(pendingBackupNewPassword.constData(), pendingBackupNewPassword.size());
    pendingBackupAccountId.clear();
    wipeOwned(pendingBackupCode);
    wipeOwned(pendingBackupNewPassword);

    struct Prepared {
        QString verifier, newSalt, newCredential;
        bool notACode = false;
        bool ok = false;
    };

    // On a worker: the verifier and the credential are Argon2id derivations.
    const QByteArray identity = socket_.currentServerIdentityKey();
    const quint64 generation = socket_.connectionGeneration_;
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [this, watcher, generation, accountId] {
        Prepared p = watcher->future().takeResult();
        watcher->deleteLater();

        if (generation != socket_.connectionGeneration_ || !socket_.canSend()) {
            wipeOwned(p.newCredential);
            return;
        }

        // Not a code at all: refused here, as the server would refuse it.
        if (p.notACode) {
            socket_.queueFrame(Magic::BackupRecoveryResponse, QByteArrayLiteral("{\"error\":\"INVALID_CODE\"}"));
            return;
        }
        if (!p.ok) {
            socket_.queueFrame(Magic::BackupRecoveryResponse, QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"));
            return;
        }

        // The code stays here; the server is sent its verifier.
        QJsonObject obj;
        obj["accountId"]   = accountId;
        obj["verifier"]    = p.verifier;
        obj["newPassword"] = p.newCredential;
        obj["newSalt"]     = p.newSalt;
        socket_.awaitedAnswers_.insert(Magic::BackupRecoveryResponse);
        socket_.sendSecureRequest(Magic::BackupRecovery, QJsonDocument(obj).toJson(QJsonDocument::Compact));
        wipeOwned(p.newCredential);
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
            wipeOwned(p.newCredential);
        }
        wipeOwned(*code);
        wipeOwned(*newPassword);
        return p;
    }));
}

void SignIn::answerRecoveryChallenge(const QJsonObject& challengeObj) {
    const QByteArray challenge = QByteArray::fromHex(challengeObj["challenge"].toString().toLatin1());
    const QByteArray salt = QByteArray::fromHex(challengeObj["salt"].toString().toLatin1());

    // Taken from the members, so they are held nowhere once the worker is done.
    auto phrase = std::make_shared<QStringList>(pendingRecoveryPhrase);
    auto newPassword = std::make_shared<QString>(pendingRecoveryNewPassword.constData(), pendingRecoveryNewPassword.size());
    const QString accountId = pendingRecoveryAccountId;
    pendingRecoveryPhrase.clear();
    wipeOwned(pendingRecoveryNewPassword);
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
    const QByteArray identity = socket_.currentServerIdentityKey();
    const quint64 generation = socket_.connectionGeneration_;
    auto* watcher = new QFutureWatcher<Signed>(this);
    connect(watcher, &QFutureWatcher<Signed>::finished, this, [this, watcher, generation, accountId] {
        Signed done = watcher->future().takeResult();
        watcher->deleteLater();

        if (generation != socket_.connectionGeneration_ || !socket_.canSend()) {
            wipeOwned(done.newCredential);
            return;
        }
        if (!done.ok) {
            QJsonObject err;
            err["error"] = QStringLiteral("SERVER_ERROR");
            socket_.queueFrame(Magic::RecoveryResponse, QJsonDocument(err).toJson(QJsonDocument::Compact));
            return;
        }

        QJsonObject verify;
        verify["accountId"]   = accountId;
        verify["signature"]   = QString::fromLatin1(done.signature.toHex());
        verify["newPassword"] = done.newCredential;
        verify["newSalt"]     = done.newSalt;
        socket_.awaitedAnswers_.insert(Magic::RecoveryResponse);
        socket_.sendSecureRequest(Magic::RecoveryVerify, QJsonDocument(verify).toJson(QJsonDocument::Compact));
        wipeOwned(done.newCredential);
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
            wipeOwned(out.newCredential);
        }
        wipeOwned(*newPassword);
        wipeOwned(*phrase);
        return out;
    }));
}

bool SignIn::acceptLoginAccount(const QJsonObject& login) {
    const QJsonObject user = login.value("user").toObject();
    const QString accountId = user.value("accountId").toString();
    const QString userId = user.value("userId").toString();
    const QString username = user.value("username").toString();

    // An account this check cannot compare is not logged in to: a user id
    // left out, or sent as a number, would skip it, and a fresh vault and DM
    // identity would follow without a word. So would an account id in
    // another letter case, which names other files on a case-sensitive disk.
    if (!AccountFiles::isAccountId(accountId) || !synapsys::model::ids::isUserId(userId) || username.trimmed().isEmpty())
        return refuseLoginAccount(QStringLiteral("BAD_ACCOUNT_ID"));

    const QString tag = LocalVault::serverTag(socket_.currentServerIdentityKey());
    const KnownAccounts::Verdict verdict = KnownAccounts::check(tag, userId.toULongLong(), username, accountId);

    // An account never seen here is the one the user asked for, by name: a
    // look-alike name, with ids of its own, is another account, and so is
    // anything once the name typed and the name answered differ.
    const bool asked = pendingUsername.isEmpty()
        || KnownAccounts::sameName(username, pendingUsername);
    if (verdict == KnownAccounts::Verdict::Same || (verdict == KnownAccounts::Verdict::New && asked)) {
        KnownAccounts::remember(tag, userId.toULongLong(), username, accountId);
        return true;
    }

    // The server says this user is another account than it said before.
    // Going on would open a fresh vault under the new id, with a new DM
    // identity and no verified contacts, and take whatever keys it hands
    // out for them on trust. Refused, and said why.
    qWarning() << "The server names another account for this user than it did before; not logging in.";
    return refuseLoginAccount(QStringLiteral("ACCOUNT_CHANGED"));
}

bool SignIn::acceptRegisteredAccount(const QByteArray& plain) {
    const QJsonObject answer = QJsonDocument::fromJson(plain).object();
    const QString status = answer.value("status").toString().toLower();
    if (status != QLatin1String("success") && status != QLatin1String("register_ok")) return true;

    const QJsonObject user = answer.value("user").toObject();
    const QString accountId = answer.value("accountId").toString();
    const QString userId = user.value("userId").toString();
    const QString username = user.value("username").toString();

    auto refuse = [this](const QString& code) {
        socket_.disconnectFromServer();
        QJsonObject refusal;
        refusal["status"] = QStringLiteral("error");
        refusal["error"] = code;
        socket_.queueFrame(Magic::RegisterResponse, QJsonDocument(refusal).toJson(QJsonDocument::Compact));
        return false;
    };

    if (!AccountFiles::isAccountId(accountId) || !synapsys::model::ids::isUserId(userId) || username.trimmed().isEmpty())
        return refuse(QStringLiteral("BAD_ACCOUNT_ID"));

    // A new account is new: an id this device keeps a vault or a record for
    // would have that account's vault set aside and a fresh one made under
    // this password. Nor is it another name than the one asked for.
    const QString tag = LocalVault::serverTag(socket_.currentServerIdentityKey());
    if (LocalVault::exists(accountId)
        || KnownAccounts::check(tag, userId.toULongLong(), username, accountId) != KnownAccounts::Verdict::New
        || (!pendingUsername.isEmpty() && !KnownAccounts::sameName(username, pendingUsername))) {
        qWarning() << "The server names an account this device knows for a new registration; not going on.";
        return refuse(QStringLiteral("ACCOUNT_CHANGED"));
    }

    KnownAccounts::remember(tag, userId.toULongLong(), username, accountId);
    return true;
}

bool SignIn::refuseLoginAccount(const QString& code) {
    lastLoginRefusalPasses_ = false;
    if (socket_.reconnecting_) socket_.onReconnectLoginFailed(code);
    else socket_.disconnectFromServer();

    QJsonObject refusal;
    refusal["status"] = QStringLiteral("error");
    refusal["error"] = code;
    socket_.queueFrame(Magic::LoginResponse, QJsonDocument(refusal).toJson(QJsonDocument::Compact));
    return false;
}

void SignIn::credentialsFor(const QStringList& passwords, QObject* context,
                            std::function<void(QStringList)> done) const
{
    // On a worker: each is an Argon2id derivation. The answer goes to
    // @p context's thread, and not at all once it is gone.
    const QString salt = sessionLoginSalt_;
    const QByteArray identity = socket_.currentServerIdentityKey();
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
        for (QString& credential : both) wipeOwned(credential);
        done(credentials);
        // The table first: its keys share the credentials' text, which is only
        // zeroed in place once nothing else holds it.
        for (QString& old : legacyFor_) wipeOwned(old);
        legacyFor_.clear();
        for (QString& credential : credentials) wipeOwned(credential);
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
            wipeOwned(secret);
        }
        return out;
    }));
}

void SignIn::withLegacy(QJsonObject& request, const QString& field, const QString& credential) {
    const QString old = legacyFor_.value(credential);
    if (!old.isEmpty()) request[field + QStringLiteral("Legacy")] = old;
}

bool SignIn::refusalPasses(const QString& error) {
    // A busy server, an address that waits, an old connection still counted
    // among the account's sessions, or logins so crowded a proof of work did not do.
    return error == QLatin1String("SERVER_BUSY") || error == QLatin1String("TOO_MANY_ATTEMPTS")
        || error == QLatin1String("TOO_MANY_SESSIONS") || error == QLatin1String("POW_REQUIRED");
}

void SignIn::sendRegister(const QString& username, const QString& password) {
    if (!socket_.isConnected()) return;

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

    const QByteArray serverKey = socket_.currentServerIdentityKey();
    const quint64 generation = socket_.connectionGeneration_;
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [this, watcher, username, generation] {
        // Taken, not copied: wiping it then wipes the only copy.
        Prepared p = watcher->future().takeResult();
        watcher->deleteLater();

        auto forget = [&p] {
            wipeOwned(p.credential);
            for (QString& code : p.codes) wipeOwned(code);
            p.codes.clear();
            wipeOwned(p.mnemonic);
        };

        if (!p.ok) {
            forget();
            messages_->processMessage("ERROR: Crypto init failed", Magic::Error);
            return;
        }

        // The connection it was made for has gone: nothing is sent on another.
        if (generation != socket_.connectionGeneration_ || !socket_.isConnected()) {
            forget();
            return;
        }

        socket_.account_.holdRegistration(p.codes, p.verifiers, p.mnemonic, p.loginSalt);

        QJsonObject obj;
        obj["username"]    = username;
        obj["password"]    = p.credential;
        obj["salt"]        = p.loginSalt;
        obj["verifiers"]   = p.verifiers;
        obj["recoveryKey"]  = QString::fromLatin1(p.recoveryKey.toHex());
        obj["recoverySalt"] = QString::fromLatin1(p.recoverySalt.toHex());
        obj["inviteCode"]   = pendingInviteCode;
        socket_.awaitedAnswers_.insert(Magic::RegisterResponse);
        socket_.sendSecureRequest(Magic::Register, QJsonDocument(obj).toJson(QJsonDocument::Compact));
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
            p.verifiers  = AccountSecurity::verifiersOf(p.codes);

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
        wipeOwned(*secret);
        return p;
    }));
}

void SignIn::sendBackupCodeRecovery(
    const QString& serverId, const QString& host, quint16 port,
    const QString& accountId,
    const QString& code,
    const QString& newPassword)
{
    // Set after connecting, which disarms the retry and with it wipes
    // whatever was pending before.
    socket_.connectAndAuthenticate(serverId, host, port, PostHandshakeAction::BackupCodeRecovery);
    pendingBackupAccountId   = accountId;
    pendingBackupCode        = code;
    pendingBackupNewPassword = newPassword;
}

void SignIn::sendSeedPhraseRecoveryRequest(
    const QString& serverId, const QString& host, quint16 port,
    const QString& accountId,
    const QStringList& phrase,
    const QString& newPassword)
{
    // Nothing is derived yet: the salt arrives with the challenge.
    socket_.connectAndAuthenticate(serverId, host, port, PostHandshakeAction::SeedPhraseRecovery);
    pendingRecoveryAccountId   = accountId;
    pendingRecoveryNewPassword = newPassword;
    pendingRecoveryPhrase      = phrase;
}

}
