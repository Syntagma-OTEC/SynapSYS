/**
 * @file SignIn.h
 * @brief Sign-in on the socket's session: salt and login, registration, the two recoveries, and what a retry logs back in with.
 * @author SashexSRB
 */
#pragma once

#include <functional>

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QStringList>

#include "src/controllers/chat/MessageController.h"

class TestClientFlows;
namespace synapsys::controller { class AuthController; }

namespace synapsys::network {

    class SocketManager;
    enum class PostHandshakeAction;

    /** The pending and session credentials and the sign-in requests; one part of SocketManager, reached by its signIn(). */
    class SignIn : public QObject {
    public:
        SignIn(SocketManager& socket, controller::MessageController* messages);

        /** @brief The credential this session logged in with, for remembering the login; while one is answered, the one it was made with. */
        QString sessionCredential() const { return pendingCredential_.isEmpty() ? sessionPasswordHash_ : pendingCredential_; }

        /** @brief The token this session logs back in with, for remembering the login; while one is answered, the one it handed out. */
        QString sessionResumeToken() const { return issuedResumeToken_.isEmpty() ? sessionResumeToken_ : issuedResumeToken_; }

        /** @brief Whether the last login refused was refused for the moment only. */
        bool lastLoginRefusalPasses() const { return lastLoginRefusalPasses_; }

        /** @brief Connects and recovers the account with a backup code. */
        void sendBackupCodeRecovery(const QString& serverId, const QString& host, quint16 port, const QString& accountId,
                                    const QString& code, const QString& newPassword);

        /** @brief Connects and starts seed-phrase recovery by asking for a challenge. */
        void sendSeedPhraseRecoveryRequest(const QString& serverId, const QString& host, quint16 port, const QString& accountId,
                                           const QStringList& phrase, const QString& newPassword);

    private:
        // Only AuthController turns a password into a credential (the test of the derivation aside).
        friend class synapsys::controller::AuthController;
        friend class ::TestClientFlows;
        friend class SocketManager;
        friend class AccountSecurity;

        /** @brief What the read handler does after a sign-in answer: go on, skip the frame, or stop (the connection may be gone). */
        enum class Next { Go, Skip, Stop };

        /** @brief Each password's login credential, derived on a worker (Argon2id); @p done on @p context's thread, wiped after. */
        void credentialsFor(const QStringList& passwords, QObject* context, std::function<void(QStringList)> done) const;

        /** @brief Takes a new connection's name, password, credential, token and invite code; what was pending is wiped. */
        void begin(const QString& username, const QString& password, const QString& credential, const QString& inviteCode,
                   const QString& resumeToken);

        /** @brief Sends what @p action asks once the handshake is through. @return Whether an answer is awaited. */
        bool afterHandshake(PostHandshakeAction action);

        /** @brief Takes the answer to this connection's login: a proof of work again, a refusal, the account check, the salt and token. */
        Next onLoginAnswer(const QJsonObject& login, bool success);

        /** @brief Answers the recovery challenge this connection asked for; anything else is ignored. */
        void onRecoveryChallenge(const QByteArray& plain);

        /** @brief The login went through: what it was made with becomes what a retry logs back in with. */
        void onLoginSucceeded();

        /** @brief Connects again with what the session logged in with, for a retry. */
        void logBackIn();

        /** @brief The session is over: what a retry would log in with is wiped. */
        void forgetSession();

        /** @brief Overwrites and empties every pending password, credential, token and phrase. */
        void wipe();

        /** @brief Sends a registration request. */
        void sendRegister(const QString& username, const QString& password);

        /** @brief Asks for the account's login salt, and with it whether a proof of work is wanted. */
        void askLoginSalt();

        /** @brief Derives the credential from the salt the server answered with, and logs in. */
        void onLoginSalt(const QByteArray& plain);

        /** @brief Derives the backup-code recovery request on a worker and sends it. */
        void prepareBackupCodeRecovery();

        /** @brief Signs the recovery challenge with the phrase, on a worker, and sends the answer. */
        void answerRecoveryChallenge(const QJsonObject& challengeObj);

        /** @brief Checks the account a successful login names against the one known for the user. */
        bool acceptLoginAccount(const QJsonObject& login);

        /** @brief Checks the account a successful registration names: refused (ACCOUNT_CHANGED) when this device knows it. @return false if refused. */
        bool acceptRegisteredAccount(const QByteArray& plain);

        /** @brief Ends the connection and answers the login with a refusal. @return false, for the caller to return. */
        bool refuseLoginAccount(const QString& code);

        /** @return Whether @p error is a refusal that passes; see lastLoginRefusalPasses(). */
        static bool refusalPasses(const QString& error);

        /** @brief Adds @p field + "Legacy" to @p request, if @p credential has one in legacyFor_. */
        void withLegacy(QJsonObject& request, const QString& field, const QString& credential);

        SocketManager& socket_;
        controller::MessageController* messages_;

        QString pendingUsername;            ///< Account name held until the handshake completes.
        QString pendingPassword_;           ///< The password as typed, until it is a credential.
        QString pendingCredential_;         ///< The credential of the login in flight, until it is answered.
        QString pendingLegacyCredential_;   ///< The credential from before protocol 53 that goes with it, while needed.
        bool pendingByPassword_ = false;    ///< The login in flight was made with the password, not a token or a kept credential.
        int powRetries_ = 0;                ///< How often this login was sent back for a proof of work; it gives up after two.
        QString pendingResumeToken_;        ///< The resume token the login in flight logs in with.
        QString issuedResumeToken_;         ///< The resume token its answer handed out.
        QString pendingLoginSalt_;          ///< The login salt of the login in flight.
        QString pendingInviteCode;          ///< Invite code held until the handshake completes.
        QString pendingNewCredential_;      ///< A new credential sent with a password change, until it is accepted.
        bool lastLoginRefusalPasses_ = false;

        QString pendingBackupAccountId;     ///< A backup-code recovery's account, code and new password, until the handshake.
        QString pendingBackupCode;
        QString pendingBackupNewPassword;
        QString pendingRecoveryAccountId;   ///< A seed-phrase recovery's account, new password and phrase, until the challenge.
        QString pendingRecoveryNewPassword;
        QStringList pendingRecoveryPhrase;
        bool awaitingRecoveryChallenge_ = false;  ///< Its request went out on this connection and the challenge is awaited.

        QString sessionUsername_;           ///< What a retry logs back in with; zeroed the moment retrying is disarmed.
        QString sessionPasswordHash_;       ///< A password equivalent, held only on a server that hands out no resume tokens.
        QString sessionLegacyCredential_;   ///< The credential from before protocol 53 for the same password, while needed.
        QString sessionResumeToken_;        ///< Single-use; held instead of the credential when the server hands them out.
        QString sessionLoginSalt_;          ///< The account's login salt, for credentialsFor().
        bool sessionLegacy_ = false;        ///< The account keeps a password or code from before protocol 53, as its login said.

        /** @brief The credential from before protocol 53 for each one credentialsFor() made, while sessionLegacy_; wiped once handed on. */
        mutable QHash<QString, QString> legacyFor_;
    };

}
