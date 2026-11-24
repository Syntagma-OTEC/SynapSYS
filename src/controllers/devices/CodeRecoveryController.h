/**
 * @file CodeRecoveryController.h
 * @brief Recovery on any device with a backup code (17d-3): the code key, the keyring, the list, the history.
 * @author SashexSRB
 *
 * Two ways in, one way through:
 *
 *   A  the login page's "Recover with a backup code" (password forgotten):
 *      the recovery answer hands out the code's wrap; it is held here with
 *      the code until the sign-in with the new password finds this device
 *      unlinked (a new vault: the old one does not open with it), then:
 *   B  the link page's "Use a backup code" (password known, no other device
 *      at hand): BACKUP_CODE_OPEN spends the code and hands out its wrap.
 *
 * Then, on a worker: the code opens CK (CodeWraps::openCk), CK the keyring,
 * which holds the account keys with every SK and the DM identity. Here: the
 * account's list is fetched and checked under that identity (and no older
 * than the keys) before anything is written; then the keys and the identity
 * are kept, the list is signed one version up with this device on it, and
 * published with the code's admit token; HELLO again answers linked.
 *
 * A full list makes room (E1): the device the server saw longest ago goes
 * in the same publish, and once the history is here the rest of a removal
 * follows (DevicesController::completeRemoval(): new SK and CK, new codes
 * wrapping them, the keys to the others), with the sign-in's password (A),
 * the password typed with the code (B, BackupCodeDialog asks for it when
 * the list it fetched first is full), or asked for then (roomPasswordWanted()).
 * B fetches the list before the code is spent, so a list that cannot make
 * room spends nothing (TOO_MANY_DEVICES). The sync log is then
 * read from its start (a new device has no cursor), with how far it is on
 * the link page, and the account comes back with its history. Once the
 * first whole read is done, B makes a fresh set of codes (A's sign-in
 * already did: a recovery leaves none); the codes page says the code used
 * is spent.
 *
 * Errors, as failed() says them: INVALID_CODE (wrong code), NO_WRAP (codes
 * from before 17d-3), RATE_LIMITED, NO_IDENT (the keyring holds no
 * identity), BAD_WRAP (it does not open), BAD_LIST, DISCONNECTED, or the
 * server's code for a refused list.
 *
 * Every secret (the code, CK, the ring, the admit token) is wiped once used.
 */

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>

#include "src/vault/CodeWraps.h"
#include "src/crypto/DeviceList.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

class DevicesController;
class AuthController;
class DmIdentityController;
class MessageController;
class SyncLogController;

/**
 * @class CodeRecoveryController
 * @brief Brings the account to this device with a backup code, with its history.
 */
class CodeRecoveryController : public QObject {
    Q_OBJECT
public:
    /** @brief Where a recovery stands. */
    enum class State {
        Idle,        ///< Nothing under way.
        Opening,     ///< BACKUP_CODE_OPEN is out (B).
        Unwrapping,  ///< The code opens CK and the keyring, on a worker.
        Admitting,   ///< The list with this device on it is fetched and published.
        Restoring,   ///< Linked: the sync log is read from its start.
        Done,        ///< Everything the log held is here.
        Failed       ///< See error().
    };
    Q_ENUM(State)

    /** @brief How long a held wrap (A) is good for: the admit token's life on the server. */
    static constexpr qint64 kHeldForMs = 15LL * 60 * 1000;

    CodeRecoveryController(session::ClientSession* session, MessageController* messageController,
                           network::SocketManager* socketManager, AuthController* auth, DmIdentityController* identity,
                           QObject* parent = nullptr);
    ~CodeRecoveryController() override;

    /** @brief Connects the frames and the device's state. Call once. */
    void connectSignals();

    /** @brief The sync log, whose first read is the restore's progress. */
    void setSyncLog(SyncLogController* sync);

    /** @brief The devices, whose removal path finishes making room (completeRemoval()). */
    void setDevices(DevicesController* devices);

    /** @brief Whether this sign-in issued a new recovery phrase and codes (A): no fresh set is made here then. */
    void setProvisioningDue(std::function<bool()> due) { provisioningDue_ = std::move(due); }

    State state() const { return state_; }

    /** @return Why it failed (see the file comment); empty otherwise. */
    QString error() const { return error_; }

    /** @return The state the last failure came in (Opening: the code's own answer, which its pop-up shows). */
    State failedIn() const { return failedIn_; }

    /** @return Whether a recovery is under way (Opening to Restoring). */
    bool busy() const;

    /** @return Whether the link page shows the restore (Unwrapping to Done) rather than the words. */
    bool restoring() const;

    /** @return 0..100 while restoring; -1 while how far is not known. */
    int percent() const;

    /** @return Whether a recovery answer's wrap waits for the sign-in (A). */
    bool holdsRecovery() const;

    /** @return Whether this recovery came from the login page's recovery (A), whose sign-in issues the new codes. */
    bool viaRecovery() const { return fromRecovery_; }

    /** @return Whether the next codes page says the code used is spent; asking clears it. */
    bool takeSpentCodeLine();

    /** @return Whether the list fetched for B is full: a device goes to make room for this one. */
    bool roomNeeded() const { return prefetchRoom_.needed && prefetchRoom_.possible; }

    /** @return Whether making room wants the password typed with the code (no password sign-in to use). */
    bool roomPasswordNeeded() const;

    /** @brief For the UI harness: shows a state without a server. */
    void showStateForTests(State state, int percent = -1, const QString& error = QString());

public slots:
    /** @brief B: the code pop-up opened: the list is fetched now, so a full one is known before a code is spent. */
    void prepareCodeOpen();

    /**
     * @brief B: spends @p code to open its wrap; failed() or the restore follows.
     * @param code The code as typed.
     * @param password The password, when roomPasswordNeeded(); its credential finishes making room.
     * @return false when it could not start (busy, no account) or ended at once (failed() said why).
     */
    bool openWithCode(const QString& code, const QString& password = QString());

    /**
     * @brief A: a backup-code recovery was sent; its code is held until the answer.
     * @param accountId The account being recovered.
     * @param code The code typed.
     */
    void noteRecoverySubmitted(const QString& accountId, const QString& code);

    /** @brief This device is not on the account's list (the link page): a held wrap, or an admit not yet used, goes on. */
    void onDeviceUnlinked();

    /**
     * @brief Forgets everything of the login that ended. Call on logout.
     * @param keepHeld Keeps what a recovery on the login page handed out (A) for the sign-in that
     *        follows it: the reset every sign-in starts with must not drop it.
     */
    void resetPending(bool keepHeld = false);

    /** @brief Back to Idle after a failure the page has shown. */
    void clearError();

signals:
    void stateChanged(synapsys::controller::CodeRecoveryController::State state);
    void progressChanged();

    /** @param error See the file comment. */
    void failed(const QString& error);

    /** @brief Everything the log held is here: the link page closes. */
    void restored();

    /** @brief What prepareCodeOpen() fetched came: roomNeeded() and roomPasswordNeeded() may have changed. */
    void roomChanged();

    /**
     * @brief A device was taken off the list to make room, and the rest of its removal wants the password
     *        (none at hand, or the one given was wrong): DevicesController::completeRemoval() with it.
     * @param deviceId The device taken off.
     */
    void roomPasswordWanted(const QString& deviceId);

private:
    void setState(State state);
    void fail(const QString& error);
    void wipeHeld();

    void onRecoveryAnswered(const QJsonObject& answer);
    void onCodeOpened(const QJsonObject& answer);
    void onDeviceFrame(quint32 magic, const QJsonObject& obj);

    /** @brief The code opens CK, CK the keyring: on a worker. */
    void unwrap(const network::CodeWraps::Opening& opening, const QString& code);

    /** @brief Holds what the code opened, then fetches the list it is checked against. */
    void install(network::CodeWraps::Restored& restored);

    /** @brief Asks for the account's list, to publish it with this device on it. */
    void fetchList();

    /** @brief The list: checked under the restored identity, then the keys written and the list published. */
    void onAdmitList(const QJsonObject& answer);

    /** @brief Writes the keys and the identity the code opened (after the list checked out). */
    bool writeRestored();
    void publishWithSelf(const network::DeviceList& stored, const QHash<QString, qint64>& lastActive);

    /** @brief B: the list fetched before the code is spent. */
    void onPrefetched(const QJsonObject& answer);

    /** @brief B: spends the code once the list and the password's credential are here. */
    void continueOpen();

    /** @brief After the history: the rest of the removal that made room, or a fresh set of codes. */
    void finishCodes();

    void onReadProgress(qint64 bytesRead, qint64 bytesTotal);
    void onFirstReadDone();

    /** @return When the server last saw each own device: the fetch's times over the unlinked HELLO's. */
    QHash<QString, qint64> lastActiveWith(const QHash<QString, qint64>& fetched) const;

    session::ClientSession* session_;
    MessageController* messageController_;
    network::SocketManager* socketManager_;
    AuthController* auth_;
    DmIdentityController* identity_;
    QPointer<SyncLogController> sync_;
    QPointer<DevicesController> devices_;
    std::function<bool()> provisioningDue_;

    State state_ = State::Idle;
    State failedIn_ = State::Idle;
    QString error_;
    int percent_ = -1;

    /** @brief A: the account and code of the recovery sent, until its answer. */
    QString submittedAccount_;
    QString submittedCode_;

    /** @brief A: the wrap the answer handed out, with its code, until the sign-in finds this device unlinked. */
    QString heldAccount_;
    QString heldCode_;
    std::optional<network::CodeWraps::Opening> held_;
    qint64 heldAtMs_ = 0;
    bool heldNoWrap_ = false;   ///< The code recovered the account but had no wrap: the link page says so.

    /** @brief B: the code typed, until its answer. */
    QString openCode_;

    /** @brief B: the list fetched when the pop-up opened (prepareCodeOpen()). */
    enum class Prefetch { None, Asked, Done } prefetch_ = Prefetch::None;
    network::DeviceList::Room prefetchRoom_;
    bool openWaiting_ = false;       ///< The code waits for that list.
    bool deriving_ = false;          ///< The code waits for the password's credential.

    /** @brief The credential of the password typed with the code (B); the sign-in's is taken when wanted. */
    QString credential_;

    /** @brief What the code opened, held in memory until the list checked out; then written (installed_). */
    std::optional<network::CodeWraps::Restored> restored_;
    bool installed_ = false;

    /** @brief The device taken off the list to make room, until the rest of its removal is through. */
    QString roomFor_;
    bool followUp_ = false;          ///< DevicesController::completeRemoval() for it is under way.

    /** @brief When the server last saw each own device, from the unlinked HELLO answer. */
    QHash<QString, qint64> helloLastActive_;

    /** @brief The admit token, until the list with this device is taken. */
    QByteArray admit_;
    qint64 admitAtMs_ = 0;
    bool fromRecovery_ = false;  ///< A, not B: the sign-in issues the new codes.
    bool fetching_ = false;
    bool publishing_ = false;
    bool retriedStale_ = false;
    bool spentLine_ = false;
    quint64 generation_ = 0;
};

} // namespace synapsys::controller
