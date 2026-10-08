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

#include <QObject>
#include <QPointer>
#include <QString>
#include <QMainWindow>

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

/**
 * @class AuthController
 * @brief Drives login/registration/autologin/recovery.
 */
class AuthController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Builds the controller.
     * @param page The login page: its sign-in fields, and its forms for registering and recovering.
     * @param messageController Parses server frames and emits application events.
     * @param socketManager The connection to the server.
     * @param session The per-login session state.
     * @param serverListController Resolves which saved server is selected.
     * @param prompts How the user is asked questions.
     * @param mainWindow The main window.
     * @param parent Qt parent object.
     */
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

    /** @brief Attempts a saved-credentials login. No-op after the first call or if none are saved. */
    void tryAutoLogin();

public slots:
    /** @brief Reads the login fields and connects. */
    void handleLogin();

    /**
     * @brief Registers a new account.
     * @param username The name to claim.
     * @param password The plaintext password, hashed before it leaves.
     * @param inviteCode The invite code, if the server requires one.
     */
    void handleRegister(const QString& username, const QString& password, const QString& inviteCode);

    /** @brief Shows the login page's form for creating an account. */
    void openRegistration();

    /**
     * @brief Forgets the remembered login, if it is this account's.
     *
     * For an account that has just been deleted: its password logs into
     * nothing any more, and the next start would only fail with it.
     *
     * @param serverId The saved-server entry the account was on.
     * @param username The account name.
     */
    void forgetRememberedLoginFor(const QString& serverId, const QString& username);

    /** @brief Shows the login page's form for recovering an account. */
    void openRecovery();

signals:
    /**
     * @brief Emitted first thing inside handleLogin(), before any field is read.
     *
     * Wired synchronously, so the full session reset completes before the
     * login continues.
     */
    void aboutToLogin();

    /**
     * @brief The account was signed into with a password that misses today's rules.
     *
     * It still works; the user is told, and offered the change.
     */
    void weakPasswordInUse();

    /**
     * @brief The server accepted an account; DM identity can be provisioned.
     *
     * The secret is derived from the password under its own domain, identically
     * by login, registration and auto-login, so all three seal the stores the
     * same way. It is not the value the server receives.
     *
     * @param accountId The account that was accepted.
     * @param storageSecret The secret the local DM stores are sealed under.
     */
    void dmIdentityProvisioningNeeded(const QString& accountId, QString storageSecret);

    /**
     * @brief A backup-code recovery was submitted to the server.
     *
     * Carries the code so the vault can be reopened through that code's wrap,
     * but only once the server accepts the recovery.
     *
     * @param accountId The account being recovered.
     * @param code The backup code supplied.
     * @param newSecret The storage secret to re-wrap under.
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

private slots:
    /** @brief Asks whether to save the credentials that just logged in. */
    void confirmRememberedLogin();

private:
    /**
     * @brief The wait from confirming a registration or a login until it is through; made on first use.
     *
     * Held weakly: it is the login page's child, and goes with it when the
     * window closes, before the connection's last word reaches stopWaiting().
     */
    QPointer<BusyOverlay> waiting_;

    /** @brief Shows that wait, saying @p label, once the connection has been asked for. */
    void startWaiting(const QString& label);

    /** @brief Ends that wait, however the registration or login ended. */
    void stopWaiting();

    /** @brief The login page. */
    LoginPage*              page_;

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
     * @brief Saves what logs in again for auto-login.
     *
     * The resume token where the server hands them out, and the credential
     * only where it does not.
     *
     * @param serverId The server they belong to.
     * @param username The account name.
     * @param resumeToken The token the login handed out, or empty.
     * @param credential The login credential, bound to that server, for a server without tokens.
     * @param storageSecret The local vault secret derived from the password.
     */
    void persistRememberedCredentials(const QString& serverId, const QString& username,
                                      const QString& resumeToken, const QString& credential,
                                      const QString& storageSecret);

    /**
     * @brief Saves the token a login that was not asked for handed out, a retry's.
     *
     * Each login hands out the next token and the one before it stops
     * working once that one is used, so a remembered login keeps up.
     */
    void refreshRememberedToken();

    /**
     * @brief The saved server selected on the login page, or a warning.
     *
     * Recovery goes there, like a login: the socket's last server may be
     * another one, or none at all in a run that has not connected yet.
     *
     * @param server Filled in when one is selected.
     * @return Whether one is.
     */
    bool selectedServer(model::SavedServer& server);


    /** @brief Zeroes and drops both pending vault secrets. */
    void clearPendingSecrets();

    /** @brief Forgets any saved credentials. */
    void clearRememberedCredentials();

    /** @brief True once tryAutoLogin() has run, so it runs only once. */
    bool autoLoginAttempted_ = false;

    /** @brief Whether the user ticked "remember me" on the pending login. */
    bool pendingRememberFlag_ = false;

    /** @brief Whether the password the pending login was typed with misses PasswordPolicy's rules; never the password itself. */
    bool pendingWeakPassword_ = false;

    /** @brief Whether the session that is up is a remembered one, whose newest token is saved. */
    bool rememberedSession_ = false;

    /** @brief Account name of the pending login, saved if it succeeds. */
    QString pendingRememberUsername_;

    /** @brief Server of the pending login, saved if it succeeds. */
    QString pendingRememberServerId_;

    /** @brief Storage secret of the pending login, saved if it succeeds. */
    QString pendingRememberStorageSecret_;

    /** @brief Storage secret of the pending login, emitted once it succeeds. */
    QString pendingStorageSecret_;
};

} // namespace synapsys::controller