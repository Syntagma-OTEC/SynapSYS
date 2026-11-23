/**
 * @file LinkController.h
 * @brief Linking a new device to the account, from either side (linked devices, 17d).
 * @author SashexSRB
 *
 * The new device (signed in with the password, not on the account's list)
 * shows six words and waits (LINK_WAIT). A device already linked types them
 * and joins (LINK_JOIN); the server pairs the two and relays opaque payloads
 * between them (LINK_MSG, at most 8 unacknowledged each way). Over that:
 *
 *   1. both send a CPace share (crypto/CPace.h), keyed by the words and the
 *      link's sid; both derive the same ISK only if the words match;
 *   2. both send a confirmation tag; a wrong tag means the words did not
 *      match: the link ends (MISMATCH) and the new device shows new words;
 *   3. the old device shows the new one's platform and asks for a name;
 *      accept() sends "go" and streams the account's stores (LinkTransfer),
 *      deny() ends the link (DENIED);
 *   4. the new device writes every item under its own master key;
 *   5. the old device signs the list one version up with the new device on
 *      it and publishes it; the server ends the link (LINKED) and tells the
 *      account's devices; the new device reads the identity it was sent and
 *      names itself again (DmIdentityController::reloadAfterLink()), now linked.
 *
 * Handshake payloads are compact JSON {t: "share"|"tag"|"go", ...}; after
 * "go" every payload is a LinkTransfer stream message. Every payload is
 * acknowledged at once. Words are good for one try: any failure on the new
 * device brings new words.
 *
 * No UI of its own: the LinkNewDevice page and the LinkTypeWords pop-up code
 * against this API.
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

#include "src/crypto/DeviceList.h"
#include "src/network/LinkTransfer.h"
#include "src/crypto/CPace.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

class MessageController;

/**
 * @class LinkController
 * @brief Runs one link at a time, as the new device or as the device already linked.
 */
class LinkController : public QObject {
    Q_OBJECT
public:
    /** @brief Which side of a link this device is. */
    enum class Role {
        None,       ///< No link under way.
        NewDevice,  ///< Being linked: shows the words, receives the stores.
        OldDevice   ///< Already linked: types the words, sends the stores.
    };
    Q_ENUM(Role)

    /** @brief Where a link stands. */
    enum class State {
        Idle,            ///< Nothing under way.
        Waiting,         ///< New device: words shown, waiting for a linked device to join.
        Joining,         ///< Old device: joined, waiting for the server to pair the two.
        Exchanging,      ///< Both: the key exchange and confirmation are under way.
        ConfirmOnOther,  ///< New device: words matched; waiting for the other device to accept.
        Confirm,         ///< Old device: words matched; accept(name) or deny() (peerPlatform() is known).
        Transferring,    ///< Both: the stores are on their way (progressChanged()).
        Finishing,       ///< New: stores in, waiting to be on the list. Old: publishing the list.
        Done,            ///< Linked; linked() was said.
        Failed           ///< Ended; error() says why. The new device shows new words at once.
    };
    Q_ENUM(State)

    /**
     * @brief Builds the controller.
     * @param session The per-login session state.
     * @param messageController Where link and device-list frames come from.
     * @param socketManager The connection.
     * @param parent Qt parent.
     */
    LinkController(session::ClientSession* session, MessageController* messageController,
                   network::SocketManager* socketManager, QObject* parent = nullptr);
    ~LinkController() override;

    /** @brief Connects the frames it listens to. Call once. */
    void connectSignals();

    /**
     * @brief Sets how the new device takes up the identity it was sent (DmIdentityController::reloadAfterLink).
     * @param reload Reads it and names the device to the server again; false when it does not open.
     */
    void setReloadHook(std::function<bool()> reload);

    /**
     * @brief Sets how the new device checks what it was sent before saying "done" (DmIdentityController::transferredIdentityValid).
     * @param check true when the identity it was sent signed the account's list it was sent with.
     */
    void setIdentityCheck(std::function<bool()> check);

    /**
     * @brief Sets how the new device's name reaches the account's other devices (DmMessageController::sendOwnControl).
     * @param sender Sends the marker.
     */
    void setOwnControlSender(std::function<bool(const QString&)> sender);

    /**
     * @brief Sets who wrote to the sync log, as the old device sends it and the new one takes it (17d-3).
     * @param source The old device's SyncLogController::gateSeed().
     * @param sink The new device's SyncLogController::takeSeed().
     */
    void setGateHooks(std::function<QJsonObject()> source, std::function<bool(const QJsonObject&)> sink);

    /** @return This device's side of the link under way. */
    Role role() const { return role_; }

    /** @return Where the link stands. */
    State state() const { return state_; }

    /** @return The new device's words (NewDevice, from Waiting on); empty otherwise. */
    QStringList words() const { return words_; }

    /** @return The new device's platform, as it said ("linux", "windows", "macos", "other"); OldDevice, from Confirm on. */
    QString peerPlatform() const { return peerPlatform_; }

    /** @return The other device's id, once paired. */
    QString peerDeviceId() const { return peerDeviceId_; }

    /** @return Item bytes moved so far (Transferring). */
    qint64 bytesDone() const { return done_; }

    /** @return The estimated item bytes in all (Transferring). */
    qint64 bytesTotal() const { return total_; }

    /**
     * @return Why the last link failed: WORDS_MISMATCH, DENIED, NO_PENDING_LINK, RATE_LIMITED, EXPIRED,
     *         REPLACED, GONE, RESET, TRANSFER_FAILED, TOO_MANY_DEVICES, PUBLISH_FAILED, NOT_LINKED,
     *         NOT_UNLINKED, INVALID_WORDS, DISCONNECTED, or a server reason (FLOW_CONTROL, TOO_LARGE, ...).
     */
    QString error() const { return error_; }

    /** @return For RATE_LIMITED: seconds until another try is allowed; 0 otherwise. */
    int retryAfterSeconds() const { return retryAfter_; }

    /** @brief Ends whatever is under way without a word to the user, and wipes its secrets. Call on logout. */
    void resetPending();

public slots:
    /**
     * @brief New device: makes six words and waits for a linked device to type them.
     * @return false when this device is linked already, or the vault is not open (error() NOT_UNLINKED).
     */
    bool startNewDevice();

    /**
     * @brief Old device: joins the pending link with the words the new device shows.
     * @param words The six words as typed (normalized here).
     * @return false when the words are not six BIP39 words (INVALID_WORDS), this device is not
     *         linked (NOT_LINKED), or a link is under way.
     */
    bool startOldDevice(const QStringList& words);

    /**
     * @brief Old device, in Confirm: names the new device and sends it the account.
     * @param name What to call it (cleaned; may be empty).
     * @return false when not in Confirm.
     */
    bool accept(const QString& name);

    /** @brief Old device, in Confirm: refuses the new device; the link ends (DENIED). */
    void deny();

    /** @brief Ends the link from this side (both roles). The new device goes Idle, not to new words. */
    void cancel();

    /** @brief The new device is linked now (DmIdentityController::deviceStateChanged Linked). */
    void onDeviceLinked();

signals:
    /** @brief state() changed. */
    void stateChanged(synapsys::controller::LinkController::State state);

    /** @brief New device: words() changed (a new set to show). */
    void wordsChanged(const QStringList& words);

    /**
     * @brief Old device: the words matched; ask for the new device's name.
     * @param platform What the new device runs on.
     */
    void confirmRequested(const QString& platform);

    /**
     * @brief The transfer moved on.
     * @param done Item bytes so far.
     * @param total The estimated total.
     */
    void progressChanged(qint64 done, qint64 total);

    /**
     * @brief The link went through.
     * @param deviceId Old device: the new device's id. New device: its own.
     * @param name Old device: the name given. New device: its own name as the old device gave it.
     * @param platform Old device: the new device's platform; new device: its own.
     */
    void linked(const QString& deviceId, const QString& name, const QString& platform);

    /**
     * @brief The link failed or was ended.
     * @param error See error().
     * @param retryAfterSeconds For RATE_LIMITED, how long to wait; 0 otherwise.
     */
    void failed(const QString& error, int retryAfterSeconds);

private:
    /** @brief A link frame. */
    void onLinkFrame(quint32 magic, const QJsonObject& obj);

    /** @brief One payload from the paired device. */
    void onPayload(const QByteArray& payload);

    /** @brief A handshake message from the paired device. */
    void onHandshake(const QJsonObject& msg);

    /** @brief Sends a handshake message. */
    void sendHandshake(const QJsonObject& msg);

    /** @brief Sends transfer payloads while the window has room; finishes the transfer when it is through. */
    void pump();

    /** @brief Old device: the new device said "done", authenticated; the list with it goes. */
    void publishList();

    /** @brief New device: reads what it was sent and names itself again. */
    void takeUpLink();

    /** @brief Ends the link with @p error; the new device then shows new words. */
    void fail(const QString& error, int retryAfterSeconds = 0, bool tellPeer = true, const QString& endReason = QString());

    /** @brief Sets state() and says so. */
    void setState(State state);

    /** @brief Wipes the secrets and the transfer of the link under way. */
    void clearLink();

    session::ClientSession* session_;
    MessageController* messageController_;
    network::SocketManager* socketManager_;

    std::function<bool()> reloadHook_;
    std::function<bool()> identityCheck_;
    std::function<bool(const QString&)> ownControlSender_;
    std::function<QJsonObject()> gateSource_;
    std::function<bool(const QJsonObject&)> gateSink_;

    Role role_ = Role::None;
    State state_ = State::Idle;
    QStringList words_;
    QByteArray secret_;        ///< LinkWords::secret(words_), wiped once the exchange starts.
    QString sid_;
    QString peerPlatform_;
    QString peerDeviceId_;
    QString newName_;          ///< Old device: the name given in accept().
    QString error_;
    int retryAfter_ = 0;

    std::unique_ptr<crypto::CPace> cpace_;
    QByteArray isk_;           ///< The exchange's key, wiped with the link.
    QByteArray macKey_;        ///< LinkTransfer::macKey(isk_), for the tags after the ISK is wiped; wiped with the link.
    bool tagSent_ = false;
    bool peerTagOk_ = false;
    bool streaming_ = false;   ///< New device: "go" came; payloads are the transfer now.

    std::unique_ptr<network::LinkTransfer::Writer> writer_;
    std::unique_ptr<network::LinkTransfer::Reader> reader_;
    std::shared_ptr<QByteArray> readerKey_;  ///< The master key copy the writer reads with, wiped with it.
    int inFlight_ = 0;         ///< Payloads sent and not yet acknowledged.
    qint64 done_ = 0;
    qint64 total_ = 0;
    bool publishing_ = false;
    bool reloaded_ = false;
    std::optional<network::DeviceList> published_;  ///< Old device: the list it published, kept once taken.

    /** @brief Most payloads in flight; the server allows 8. */
    static constexpr int kWindow = 8;

    /** @brief How long a new device waits before asking again when another link is under way (LINK_BUSY). */
    static constexpr int kBusyRetryMs = 30 * 1000;
};

} // namespace synapsys::controller
