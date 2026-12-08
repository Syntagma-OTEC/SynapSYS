/**
 * @file AccountSecurity.cpp
 * @brief The signed-in account's backup codes, recovery phrase, deletion and Apoptosis Code, on the socket's session.
 * @author SashexSRB
 */
#include "AccountSecurity.h"

#include "SocketManager.h"
#include "src/crypto/Bip39.h"
#include "src/crypto/SecretWipe.h"
#include "src/shared/LoginCredential.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"

#include <QDebug>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#include <memory>
#include <sodium.h>

namespace synapsys::network {

using synapsys::crypto::wipeOwned;

namespace {
    /** @brief The server's id of the set whose verifiers are @p verifiers (CodeWraps::setIdOf()). */
    QByteArray setIdFor(const QJsonArray& verifiers) {
        QStringList hex;
        for (const QJsonValue& v : verifiers) hex << v.toString();
        return CodeWraps::setIdOf(hex);
    }
}

AccountSecurity::AccountSecurity(SocketManager& socket, controller::MessageController* messages)
    : socket_(socket), messages_(messages)
{
    // The codes are made here and never sent, so it is here that they are
    // handed on once the server has taken their verifiers.
    connect(messages_, &controller::MessageController::registerSuccessful, this, [this](const User& user, const QString& accountId) {
        registeredSalt_ = pendingRegisterSalt_;
        registeredUsername_ = user.username();
        pendingRegisterSalt_.clear();
        lastCodeSetId_ = pendingSetId_;
        emit registrationComplete(user, accountId, pendingBackupCodes_, pendingMnemonic_);
        wipePendingCodes();
    });
    connect(messages_, &controller::MessageController::registerFailed, this, [this](const QString&) { wipePendingCodes(); });

    // What the server says of the account's code after it was set or its extra sign-in removed.
    connect(messages_, &controller::MessageController::apoptosisAnswered, this, [this](bool ok, const QJsonObject& state, const QString& error) {
        if (ok) {
            wipeOwned(apoptosisCredential_);
            apoptosisState_ = state;
            emit apoptosisStateChanged(apoptosisState_);
        }
        emit apoptosisAnswered(ok, error);
    });

    connect(messages_, &controller::MessageController::recoveryProvisionAccepted, this, [this]() {
        lastCodesWrapped_ = pendingCodesWrapped_;
        lastCodeSetId_ = pendingSetId_;
        emit recoveryProvisioned(pendingBackupCodes_, pendingMnemonic_);
        wipePendingCodes();
    });
    connect(messages_, &controller::MessageController::recoveryProvisionFailed, this, [this](const QString&) { wipePendingCodes(); });

    connect(messages_, &controller::MessageController::backupCodeRegenerationAccepted, this, [this]() {
        lastCodesWrapped_ = pendingCodesWrapped_;
        lastCodeSetId_ = pendingSetId_;
        emit backupCodesIssued(pendingBackupCodes_);
        wipePendingCodes();
    });
    connect(messages_, &controller::MessageController::backupCodeRegenerationFailed, this, [this](const QString&) { wipePendingCodes(); });
}

QJsonArray AccountSecurity::verifiersOf(const QStringList& codes) {
    QJsonArray out;
    for (const QString& code : codes) out.append(synapsys::auth::backupCodeVerifier(code));
    return out;
}

void AccountSecurity::holdRegistration(const QStringList& codes, const QJsonArray& verifiers, const QStringList& mnemonic, const QString& salt) {
    wipePendingCodes();
    pendingBackupCodes_ = codes;
    pendingSetId_ = setIdFor(verifiers);
    pendingMnemonic_ = mnemonic;

    // The code shown after the account is made is derived under the same salt.
    pendingRegisterSalt_ = salt;
}

void AccountSecurity::onLoginAnswer(const QJsonObject& login, bool success) {
    // Logged in with the password, to an account the server says has no
    // recovery key: issued anew once the DM identity is up, under the
    // credential just sent.
    const bool typed = socket_.signIn_.pendingByPassword_;
    const bool mustChange = User::fromJsonObject(login.value("user").toObject()).mustChangePassword();
    wipeOwned(recoveryCredential_);
    if (success && typed && login.value("recoveryUnset").toBool() && !mustChange) recoveryCredential_ = socket_.signIn_.pendingCredential_;
    if (!success) return;

    // Whether this device erases its copy of the account, now, before any of
    // it is opened; and the account's code. An account with no code, logged
    // in to with the password, has one set up under the credential just sent.
    onLoginApoptosis(login);
    wipeOwned(firstLoginCode_.credential);
    firstLoginCode_ = FirstLoginCode();

    // A retry resumes the session it belongs to, and keeps what that session held.
    if (socket_.reconnecting_) return;
    wipeOwned(apoptosisCredential_);
    if (typed && apoptosisState_.value("state").toString() == QLatin1String("none") && !mustChange)
        apoptosisCredential_ = socket_.signIn_.pendingCredential_;
}

void AccountSecurity::addFirstLoginCode(QJsonObject& login) const {
    // A new account's code, chosen before it could sign in, goes with its first login.
    if (!firstLoginCode_.credential.isEmpty() && firstLoginCode_.server == socket_.currentServerIdentityKey()
        && firstLoginCode_.username == socket_.signIn_.pendingUsername.trimmed().toCaseFolded()) {
        login["apoptosis"] = firstLoginCode_.credential;
        login["apoptosisOwn"] = firstLoginCode_.own;
    }
}

void AccountSecurity::keepLoginCredential(const QString& credential) {
    // Kept apart for a recovery on this device remaking the codes; dropped once linked otherwise.
    wipeOwned(loginCredential_);
    loginCredential_ = QString(credential.constData(), credential.size());
}

void AccountSecurity::endSession() {
    // What the session held for its account's code: a retry keeps it, the end of the session does not.
    wipeOwned(apoptosisCredential_);
    apoptosisState_ = QJsonObject();
    accountErased_ = false;
}

void AccountSecurity::wipe() {
    wipeOwned(loginCredential_);
    wipeOwned(recoveryCredential_);
    wipePendingCodes();
}

void AccountSecurity::wipePendingCodes() {
    wipeOwned(pendingBackupCodes_);

    // The recovery phrase is made and shown with the codes, and goes with them.
    wipeOwned(pendingMnemonic_);
}

void AccountSecurity::sendCodeSet(Magic magic, Magic answer, const QStringList& codes, const QJsonArray& verifiers,
                                  const CodeWraps::Made& wraps, const QString& currentHash, QString& legacy, QJsonObject request) {
    wipePendingCodes();
    pendingBackupCodes_ = codes;
    pendingSetId_ = setIdFor(verifiers);
    pendingCodesWrapped_ = wraps.ok;

    request["current"] = currentHash;
    if (!legacy.isEmpty()) request["currentLegacy"] = legacy;
    wipeOwned(legacy);
    request["verifiers"] = verifiers;
    if (wraps.ok) {
        request["wraps"] = wraps.wraps;
        request["keyring"] = wraps.keyring;
    }
    socket_.awaitedAnswers_.insert(answer);
    socket_.sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

void AccountSecurity::onLoginApoptosis(const QJsonObject& login) {
    apoptosisState_ = login.value("apoptosis").toObject();

    // Only a sign-in typed on this device can have been made with the code:
    // on a resumed one these would be a server's word for something that
    // cannot have happened, and they erase, so they are not taken.
    const bool typed = socket_.signIn_.pendingByPassword_;
    accountErased_ = typed && login.value("erased").toInt() == 1;

    const QJsonObject user = login.value("user").toObject();
    const QString accountId = user.value("accountId").toString();
    const quint64 userId = user.value("userId").toString().toULongLong();
    const QString serverTag = LocalVault::serverTag(socket_.currentServerIdentityKey());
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
    if (erase && !socket_.reconnecting_ && AccountFiles::isAccountId(accountId) && userId != 0) {
        emit accountErasureDue(accountId, userId, serverTag, user.value("username").toString());

        // Erased there and then (a direct connection): an erase cut short is
        // not marked as seen, so the next sign-in tries it again.
        erased = !LocalVault::holdsAnythingFor(accountId);
    }

    // A changed mark is kept only once the erase it asks for has been done;
    // otherwise the next typed sign-in would see it as the one already seen.
    const bool mayRecord = markChanged ? (erase && erased) : erased;
    if (shaped && mayRecord && AccountFiles::isAccountId(accountId)) settings.setValue(key, mark);

    emit apoptosisStateChanged(apoptosisState_);
}

void AccountSecurity::holdApoptosisCredential(const QString& credential) {
    wipeOwned(apoptosisCredential_);
    apoptosisCredential_ = credential;
}

void AccountSecurity::holdFirstLoginCode(const QString& code, bool own) {
    wipeOwned(firstLoginCode_.credential);
    firstLoginCode_ = FirstLoginCode();
    if (!synapsys::auth::isLoginSalt(registeredSalt_) || registeredUsername_.isEmpty() || code.isEmpty()) return;

    // Derived on a worker, as every credential is; what is kept is only that.
    FirstLoginCode pending;
    pending.server = socket_.currentServerIdentityKey();
    pending.username = registeredUsername_.trimmed().toCaseFolded();
    pending.own = own;
    const QString salt = registeredSalt_;
    const QByteArray identity = pending.server;
    auto secret = std::make_shared<QString>(code.constData(), code.size());

    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, pending]() mutable {
        pending.credential = watcher->future().takeResult();
        watcher->deleteLater();
        wipeOwned(firstLoginCode_.credential);
        firstLoginCode_ = pending;
        wipeOwned(pending.credential);
    });
    watcher->setFuture(QtConcurrent::run([secret, salt, identity] {
        QString credential;
        try {
            credential = synapsys::auth::loginCredential(*secret, salt, identity);
        } catch (const std::exception& e) {
            qWarning() << "The code's credential could not be derived:" << e.what();
        }
        wipeOwned(*secret);
        return credential;
    }));

    // Kept for this one account's first sign-in, and nothing else.
    registeredSalt_.clear();
    registeredUsername_.clear();
}

bool AccountSecurity::sendUnderPassword(Magic magic, Magic answer, const QString& current, QJsonObject obj) {
    if (!socket_.canSend() || current.isEmpty()) return false;
    obj["current"] = current;
    socket_.signIn_.withLegacy(obj, QStringLiteral("current"), current);
    socket_.awaitedAnswers_.insert(answer);
    socket_.sendSecureRequest(magic, QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return true;
}

QString AccountSecurity::notSentReason() const {
    return messages_->getErrorMessage(QLatin1String(socket_.canSend() ? "SERVER_ERROR" : "NOT_CONNECTED"));
}

void AccountSecurity::sendApoptosisSet(const QString& current, const QString& code, bool own) {
    const QString held = current.isEmpty() ? apoptosisCredential_ : current;
    if (code.isEmpty() || !sendUnderPassword(Magic::ApoptosisSet, Magic::ApoptosisSetResponse, held, {{"code", code}, {"own", own}}))
        emit apoptosisAnswered(false, notSentReason());
}

void AccountSecurity::sendApoptosisRemove(const QString& current) {
    if (!sendUnderPassword(Magic::ApoptosisRemove, Magic::ApoptosisRemoveResponse, current)) emit apoptosisAnswered(false, notSentReason());
}

void AccountSecurity::sendDataExport(const QString& currentHash) {
    if (!sendUnderPassword(Magic::DataExport, Magic::DataExportResponse, currentHash)) emit messages_->dataExportAnswered(false, {}, notSentReason());
}

bool AccountSecurity::provisionRecoveryIfDue() {
    if (recoveryCredential_.isEmpty()) return false;

    // Taken, so it is asked for once and not held after.
    QString credential = recoveryCredential_;
    recoveryCredential_.clear();
    const bool sent = socket_.canSend();
    if (sent) sendRecoveryProvision(credential);
    wipeOwned(credential);
    return sent;
}

template<typename Made, typename Work, typename Done>
void AccountSecurity::runCodeWork(const QString& currentHash, Work work, Done done) {
    const quint64 generation = socket_.connectionGeneration_;
    auto* watcher = new QFutureWatcher<Made>(this);
    // The old credential for it, taken now: credentialsFor() forgets it once its answer is handed on.
    auto legacy = std::make_shared<QString>(socket_.signIn_.legacyFor_.value(currentHash));
    connect(watcher, &QFutureWatcher<Made>::finished, this, [this, watcher, generation, legacy, done] {
        Made made = watcher->future().takeResult();
        watcher->deleteLater();
        done(made, *legacy, generation != socket_.connectionGeneration_ || !socket_.isConnected());
    });
    watcher->setFuture(QtConcurrent::run(work));
}

void AccountSecurity::sendBackupCodeRegenerate(const QString& currentHash, std::optional<CodeWraps::Material> material) {
    if (!socket_.isConnected()) return;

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
            wipeOwned(made.codes);
        }
        held->wipe();
        return made;
    }, [this, currentHash](Made& made, QString& legacy, bool stale) {
        if (stale) {
            wipeOwned(made.codes);
            return;
        }
        if (!made.ok) {
            messages_->processMessage(QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"), Magic::BackupRegenerateResponse);
            return;
        }

        sendCodeSet(Magic::BackupRegenerate, Magic::BackupRegenerateResponse, made.codes, made.verifiers, made.wraps, currentHash,
                    legacy, QJsonObject());
    });
}

void AccountSecurity::sendCodeWrapsSet(const QJsonArray& wraps, const QJsonObject& keyring, const QByteArray& setId) {
    if (!socket_.canSend() || !socket_.loggedIn_) return;
    socket_.awaitedAnswers_.insert(Magic::CodeWrapsSetResponse);

    // The set they wrap, as the server names it: wraps of a set replaced meanwhile are refused (SET_MISMATCH).
    const QJsonObject body{ { "wraps", wraps }, { "keyring", keyring }, { "setId", QString::fromLatin1(setId.toBase64()) } };
    socket_.sendSecureRequest(Magic::CodeWrapsSet, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

bool AccountSecurity::sendBackupCodeOpen(const QString& code) {
    if (!socket_.canSend() || !socket_.loggedIn_) return false;

    // On a worker: the verifier is an Argon2id derivation. The code stays here.
    auto typed = std::make_shared<QString>(code.constData(), code.size());
    const quint64 generation = socket_.connectionGeneration_;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, generation] {
        const QString verifier = watcher->future().result();
        watcher->deleteLater();
        // The connection it was for has gone: said here, as the server cannot.
        if (generation != socket_.connectionGeneration_ || !socket_.canSend()) {
            messages_->processMessage(QByteArrayLiteral("{\"error\":\"DISCONNECTED\"}"), Magic::BackupCodeOpenResponse);
            return;
        }

        // Not a code at all: refused here, as the server would refuse it.
        if (verifier.isEmpty()) {
            socket_.queueFrame(Magic::BackupCodeOpenResponse, QByteArrayLiteral("{\"error\":\"INVALID_CODE\"}"));
            return;
        }
        socket_.awaitedAnswers_.insert(Magic::BackupCodeOpenResponse);
        socket_.sendSecureRequest(Magic::BackupCodeOpen, QJsonDocument(QJsonObject{ { "verifier", verifier } }).toJson(QJsonDocument::Compact));
    });
    watcher->setFuture(QtConcurrent::run([typed] {
        QString verifier;
        try {
            verifier = synapsys::auth::backupCodeVerifier(*typed);
        } catch (const std::exception& e) {
            qWarning() << "The backup code's verifier could not be derived:" << e.what();
        }
        wipeOwned(*typed);
        return verifier;
    }));
    return true;
}

QString AccountSecurity::takeLoginCredential() {
    QString out = loginCredential_;
    loginCredential_.clear();
    return out;
}

void AccountSecurity::forgetLoginCredential() {
    wipeOwned(loginCredential_);
}

void AccountSecurity::sendAccountDelete(const QString& currentHash, bool removeMessages, bool removeMetadata) {
    if (!socket_.isConnected()) return;

    QJsonObject obj;
    obj["current"]        = currentHash;
    socket_.signIn_.withLegacy(obj, QStringLiteral("current"), currentHash);
    obj["removeMessages"] = removeMessages;
    obj["removeMetadata"] = removeMetadata;
    socket_.sendSecureRequest(Magic::AccountDelete, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void AccountSecurity::sendRecoveryProvision(const QString& currentHash) {
    if (!socket_.isConnected()) return;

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
            made.mnemonic = synapsys::crypto::generateMnemonic();
            synapsys::crypto::deriveKeypairFromMnemonic(made.mnemonic, made.recoverySalt, made.pubKey, privKey);
            made.codes = synapsys::auth::newBackupCodes();
            made.verifiers = verifiersOf(made.codes);

            // Without wraps the set still goes: they follow once this device can make them.
            if (held->isValid()) made.wraps = CodeWraps::makeAll(made.codes, *held);
            made.ok = true;
        } catch (const std::exception& e) {
            qWarning() << "Keypair generation failed:" << e.what();
            wipeOwned(made.codes);
            wipeOwned(made.mnemonic);
        }
        if (!privKey.isEmpty()) sodium_memzero(privKey.data(), static_cast<size_t>(privKey.size()));
        held->wipe();
        return made;
    }, [this, currentHash](Made& made, QString& legacy, bool stale) {
        if (stale) {
            wipeOwned(made.codes);
            wipeOwned(made.mnemonic);
            return;
        }
        if (!made.ok) {
            messages_->processMessage(QByteArrayLiteral("{\"error\":\"SERVER_ERROR\"}"), Magic::RecoveryProvisionResponse);
            return;
        }

        sendCodeSet(Magic::RecoveryProvision, Magic::RecoveryProvisionResponse, made.codes, made.verifiers, made.wraps, currentHash,
                    legacy, QJsonObject{ { "recoveryKey", QString::fromLatin1(made.pubKey.toHex()) },
                                         { "recoverySalt", QString::fromLatin1(made.recoverySalt.toHex()) } });
        pendingMnemonic_ = made.mnemonic;   // after sendCodeSet: it wipes the phrase of the set before
    });
}

}
