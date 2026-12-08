/**
 * @file AuthController.h
 * @brief Owns login, registration, auto-login, and account recovery.
 * @author SashexSRB
 *
 * Holds a ServerListController to resolve the selected server before
 * connecting, and signals the pre-login reset rather than performing it,
 * because that reset touches state this controller does not own.
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <QMainWindow>

#include "src/crypto/SecretWipe.h"
#include "src/ui/prompts/IUserPrompts.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::model { struct SavedServer; }

class BusyOverlay;
class LoginPage;

QT_BEGIN_NAMESPACE
namespace Ui { class LoginPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

class MessageController;
class ServerListController;

/** @brief Drives login/registration/autologin/recovery. */
class AuthController : public QObject {
    Q_OBJECT
public:
    /** @brief Builds the controller. */
    explicit AuthController(
        LoginPage*              page,
        MessageController*      messageController,
        network::SocketManager* socketManager,
        session::ClientSession* session,
        ServerListController*   serverListController,
        ui::IUserPrompts*       prompts,
        QMainWindow*            mainWindow,
        QObject*                parent = nullptr
    );

    /** @brief Connects MessageController's and SocketManager's auth signals. Call once. */
    void connectSignals();

    /**
     * @brief Attempts a saved-credentials login. No-op after the first call or if none are saved.
     *
     * With the app lock on, or a remembered login that keeps no device key,
     * nothing is sent yet: launchLocked() asks for the password first, and
     * resumeUnlocked() goes on with it.
     */
    void tryAutoLogin();

    /** @brief Goes on with the remembered login launchLocked() held back, now that the password has opened the vault. */
    void resumeUnlocked(const QString& storageSecret);

    /** @brief Turns the remembered login's device key off or on, as the app lock asks. */
    void setRememberedLoginLocked(const QString& accountId, bool locked, const QByteArray& masterKey);

    /** @brief Wraps a rotation's new master key under the remembered login's device key. */
    void rewrapRememberedLogin(const QString& accountId, const QByteArray& masterKey);

    /** @return Whether the session that is up is a remembered one, whose newest token is saved. */
    bool isRememberedSession() const { return rememberedSession_; }

    /** @brief What this device keeps for signing in to a saved server; read from the settings file, never the keyring. */
    struct SavedSignIn {
        QString username;          ///< The account it signs in as; empty when nothing is kept.
        bool    asksPassword = true;  ///< Nothing kept, or kept with the app lock on: the password is asked for.
    };

    /** @return What is kept for @p serverId. */
    static SavedSignIn savedSignIn(const QString& serverId);

    /** @return Whether resumeOn() would sign in to @p serverId without the password: read from the keyring itself. */
    static bool resumable(const QString& serverId);

    /** @brief Signs in to a saved server with what this device kept for it, as a start does. */
    bool resumeOn(const QString& serverId);

    /** @brief Signs in to a saved server with a password, as the sign-in page does, without it. */
    bool signInTo(const QString& serverId, const QString& username, const QString& password, bool remember);

    /** @brief Forgets what was kept for a server, which is no longer saved. */
    void forgetServer(const QString& serverId);

    /** @brief The one way a password becomes its login credential: SocketManager's worker, @p done on @p context's thread. */
    void credentialsFor(const QStringList& passwords, QObject* context, std::function<void(QStringList)> done) const;

    /** @return Whether the connection a credential would go on is up. */
    bool connected() const;

    /** @brief Changes the password: storage secrets for the vault, both credentials, the profile update; passwordChangeSent() or passwordChangeFailed(). */
    void changePassword(quint64 userId, const QString& current, const QString& next);

    /** @brief Sets the account's Apoptosis Code under @p password (empty: the credential held); answered by AccountSecurity::apoptosisAnswered(). */
    void setApoptosisCode(const QString& password, const QString& code, bool own);

    /** @brief Removes the extra sign-in a used code left, under @p password; answered by AccountSecurity::apoptosisAnswered(). */
    void removeApoptosisCode(const QString& password);

    /** @brief Asks for a copy of the account's data under @p password; answered by MessageController::dataExportAnswered(). */
    void requestDataExport(const QString& password);

public slots:
    /** @brief Reads the login fields and connects. */
    void handleLogin();

    /** @brief Registers a new account. */
    void handleRegister(const QString& username, const QString& password, const QString& inviteCode);

    /** @brief Shows the login page's form for creating an account. */
    void openRegistration();

    /** @brief Forgets the remembered login, if it is this account's. */
    void forgetRememberedLoginFor(const QString& serverId, const QString& username);

    /** @brief Forgets the remembered login, whatever account it is. */
    void forgetRememberedLogin();

    /** @brief Wipes what a login in progress holds (storage secret, device key). */
    void forgetPendingLogin();

    /** @brief Shows the login page's form for recovering an account. */
    void openRecovery();

signals:
    /** @brief A password change was sent: the vault rewraps under @p newSecret once the server agrees. */
    void passwordChangeSubmitted(const QString& oldSecret, const QString& newSecret);

    /** @brief The password change went out with the new password's @p credential. */
    void passwordChangeSent(const QString& credential);

    /** @brief The password change could not go out: no credential, or no connection. */
    void passwordChangeFailed();

    /** @brief Emitted first thing inside handleLogin(), before any field is read. */
    void aboutToLogin();

    /** @brief The account was signed into with a password that misses today's rules. */
    void weakPasswordInUse();

    /** @brief The server accepted an account; DM identity can be provisioned. */
    void dmIdentityProvisioningNeeded(const QString& accountId, QString storageSecret, QByteArray deviceKey);

    /**
     * @brief A backup-code recovery was submitted to the server.
     *
     * Carries the code so the vault can be reopened through that code's wrap,
     * but only once the server accepts the recovery.
     *
     * @param accountId The account being recovered.
     * @param code The backup code supplied.
     * @param newSecret The storage secret the new key is wrapped under.
     */
    void backupCodeRecoverySubmitted(const QString& accountId,
                                     const QString& code,
                                     const QString& newSecret);

    /**
     * @brief A seed-phrase recovery was submitted to the server.
     *
     * No secret travels with it: on success the local DM material is purged
     * rather than reopened.
     *
     * @param accountId The account being recovered.
     */
    void seedPhraseRecoverySubmitted(const QString& accountId);

    /** @brief The remembered login waits for the app lock's password before it signs in. */
    void launchLocked(const QString& accountId, const QString& username, const QString& serverName);

private:
    /** @brief Saves the login that just went through, if it was asked to be remembered, or forgets the one saved. */
    QByteArray confirmRememberedLogin(const QString& accountId);

    /** @brief What the credential store holds for a remembered login. */
    struct RememberedLogin {
        QString    token;      ///< The resume token; empty when there is nothing usable.
        QByteArray deviceKey;  ///< The key of the vault's device wrap; empty while the app lock is on.
        QString    accountId;  ///< The account whose vault holds that wrap.
    };

    /** @brief Reads the login remembered for a server. @return It, or one with an empty token when there is none of this version. */
    static RememberedLogin loadRememberedLogin(const QString& serverId);

    /** @brief loadRememberedLogin() without waiting for the credential jobs; for those jobs themselves. */
    static RememberedLogin readRememberedLogin(const QString& serverId);

    /** @brief The one login a device remembered before each server kept its own becomes its server's. */
    static void moveDeviceLogin();
    /** @brief The wait from confirming a registration or a login until it is through; made on first use. */
    QPointer<BusyOverlay> waiting_;

    /** @brief Shows that wait, saying @p label, once the connection has been asked for. */
    void startWaiting(const QString& label);

    /** @brief Ends that wait, however the registration or login ended. */
    void stopWaiting();

    /** @brief The login page; the window may destroy it before the connection is seen to end. */
    QPointer<LoginPage>     page_;

    /** @brief Its Designer form, for the sign-in fields. */
    Ui::LoginPage*          ui_;

    /** @brief Parses server frames and emits application events. */
    MessageController*      messageController_;

    /** @brief The connection to the server. */
    network::SocketManager* socketManager_;

    /** @brief The per-login session state. */
    session::ClientSession* session_;

    /** @brief Resolves which saved server is selected. */
    ServerListController*   serverListController_;

    /** @brief How the user is asked questions. */
    ui::IUserPrompts*       prompts_;

    /** @brief Parent window for dialogs. */
    QMainWindow*            mainWindow_;

    /**
     * @brief Saves what logs in again for auto-login: the resume token and the device key.
     *
     * Nothing derived from the password is kept: the device key opens a
     * wrap of its own on the vault.
     *
     * @param serverId The server they belong to.
     * @param username The account name.
     * @param accountId The account, whose vault holds the device wrap.
     * @param resumeToken The token the login handed out.
     * @param deviceKey The key of the device wrap.
     * @return false if the store refused, which forgets the login instead.
     */
    bool persistRememberedCredentials(const QString& serverId, const QString& username,
                                      const QString& accountId, const QString& resumeToken,
                                      const QByteArray& deviceKey);

    /** @brief Saves the token a login that was not asked for handed out, a retry's. */
    void refreshRememberedToken();

    /** @brief The saved server selected on the login page, or a warning. @return Whether one is. */
    bool selectedServer(model::SavedServer& server);


    /** @brief Forgets what was saved for a server, and the device wrap it opened. */
    void clearRememberedCredentials(const QString& serverId);

    /** @brief True once tryAutoLogin() has run, so it runs only once. */
    bool autoLoginAttempted_ = false;

    /** @brief The saved server a locked start signs in to, once resumeUnlocked() says. */
    QString lockedServerId_;

    /** @brief Whether the session that is up is a remembered one, whose newest token is saved. */
    bool rememberedSession_ = false;

    /** @brief The server the session that is up signed in to; whose remembered login is kept up. */
    QString sessionServerId_;

    /** @brief The login under way: what is remembered if it succeeds, and the secrets that open the vault then. */
    struct PendingSignIn {
        bool remember = false;     ///< The user ticked "remember me".
        bool weakPassword = false; ///< The password misses PasswordPolicy's rules; never the password itself.
        QString username;          ///< Saved if it succeeds.
        QString serverId;          ///< Saved if it succeeds; empty for a retry.
        QString storageSecret;     ///< With a password: emitted once it succeeds.
        QByteArray deviceKey;      ///< Remembered: opens the vault once it succeeds.

        /** @brief Notes whether to remember the login as @p name on @p server. */
        void note(bool keep, const QString& name, const QString& server) { remember = keep; username = name; serverId = server; }
        /** @brief Zeroes and drops the storage secret and the device key. */
        void wipe() { synapsys::crypto::wipeOwned(storageSecret); synapsys::crypto::wipeOwned(deviceKey); }
    } pending_;
};

} // namespace synapsys::controller