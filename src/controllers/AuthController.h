/**
 * @file AuthController.h
 * @brief Owns login, registration, autologin, and account recovery.
 * @author SashexSRB
 *
 * Extracted from AppController's auth cluster (stage 4). Depends on
 * ServerListController directly (not part of the DM-cluster "no sibling
 * pointers" rule — that constraint was specific to the four DM controllers)
 * to resolve the selected server before connecting.
 *
 * Signals a synchronous pre-login reset (aboutToLogin) back to AppController
 * rather than calling disconnectFromServer directly, since that method also
 * resets state this controller doesn't own (DM cluster, channel, typing).
 */

#pragma once

#include <QObject>
#include <QString>
#include <QMainWindow>

#include "src/ui/prompts/IUserPrompts.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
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
    explicit AuthController(
        Ui::MainWindow*         ui,
        MessageController*      messageController,
        network::SocketManager* socketManager,
        session::ClientSession* session,
        ServerListController*   serverListController,
        ui::IUserPrompts*       prompts,
        QMainWindow*            mainWindow,
        QObject*                parent = nullptr
    );

    /** @brief Connects to MessageController's/SocketManager's auth-relevant signals. Call once. */
    void connectSignals();

    /** @brief Attempts a saved-credentials login. No-op after the first call or if none are saved. */
    void tryAutoLogin();

public slots:
    void handleLogin();
    void handleRegister(const QString& username, const QString& password, const QString& inviteCode);
    void openRegisterDialog();
    void openRecoveryDialog();

signals:
    /**
     * @brief Emitted first thing inside handleLogin(), before any field is read.
     *
     * Wired with a direct (synchronous) connection to AppController::disconnectFromServer
     * so the full session reset completes before this method continues — matching
     * the original handleLogin()'s "disconnectFromServer(); ...read fields..." order.
     */
    void aboutToLogin();

    /** @brief Fired once login/register succeeds, so DmIdentityController can provision identity. */
    /**
     * @brief Emitted once the server has accepted an account, carrying the
     *        secret the local DM stores are sealed under.
     *
     * The secret is SHA-256 of the password - the same value the server holds,
     * and the same value every entry path produces, so login, registration and
     * auto-login all seal identically.
     */
    void dmIdentityProvisioningNeeded(const QString& accountId, QString storageSecret);

    /**
     * @brief Emitted when a backup-code recovery is submitted to the server.
     *
     * Carries the code so the local vault can be reopened through that code's
     * wrap once - and only once - the server accepts the recovery.
     */
    void backupCodeRecoverySubmitted(const QString& accountId,
                                     const QString& code,
                                     const QString& newSecret);

    /**
     * @brief Emitted when a seed-phrase recovery is submitted to the server.
     *
     * No secret travels with it: on success the local DM material is purged
     * rather than reopened. That is what the seed phrase is for.
     */
    void seedPhraseRecoverySubmitted(const QString& accountId);

private slots:
    void confirmRememberedLogin();

private:
    Ui::MainWindow*         ui_;
    MessageController*      messageController_;
    network::SocketManager* socketManager_;
    session::ClientSession* session_;
    ServerListController*   serverListController_;
    ui::IUserPrompts*       prompts_;
    QMainWindow*            mainWindow_;

    void persistRememberedCredentials(const QString& serverId, const QString& username, const QString& passwordHash);
    void clearRememberedCredentials();

    bool autoLoginAttempted_ = false;
    bool pendingRememberFlag_ = false;
    QString pendingRememberUsername_;
    QString pendingRememberPasswordHash_;
    QString pendingRememberServerId_;

    QString pendingStorageSecret_;
};

} // namespace synapsys::controller