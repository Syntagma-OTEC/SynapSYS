/**
 * @file DevicesController.h
 * @brief The account's own devices for Settings › Security › Devices: list, rename, remove (17d).
 * @author SashexSRB
 *
 * The list is the account's signed device list (verified under its own
 * identity key), with what this device knows of each: its name and platform
 * (DeviceIdentity for this one, DeviceNames for the others) and when the
 * server last saw it. Names never reach the server: a rename goes to the
 * account's other devices as a sealed device-name marker.
 *
 * Removing a device takes the password: the backup codes are made anew on
 * the server with it (BACKUP_REGENERATE; the codes page follows through
 * SocketManager::backupCodesIssued), then the list is published without the
 * device (the server ends its connection), and new account keys go to the
 * remaining devices as a sealed account-keys marker. Since 17d-3 the new
 * pair is made before the codes, which wrap its code key and keyring; it is
 * stored once the server took them.
 *
 * A sibling that meets sync log entries under an SK it lacks asks for it
 * (keys-need marker); answerKeysNeed() sends the pair with that SK in its ring.
 *
 * No UI of its own: the Devices card codes against this API.
 */

#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

#include "src/network/AccountKeys.h"
#include "src/network/CodeWraps.h"
#include "src/network/DeviceList.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

class MessageController;

/**
 * @class DevicesController
 * @brief Lists, renames and removes the account's devices.
 */
class DevicesController : public QObject {
    Q_OBJECT
public:
    /** @brief One row of the Devices card. */
    struct Device {
        QString deviceId;        ///< 32 lower-case hex digits.
        QString name;            ///< What the user calls it; may be empty (show a generic label then).
        QString platform;        ///< "linux", "windows", "macos", "other", or empty when this device does not know.
        qint64 lastActiveMs = 0; ///< When the server last saw it, ms since the epoch; 0 when not known.
        bool thisDevice = false; ///< The device this runs on ("This device" pill; it cannot be removed here).
    };

    /** @brief What the controller is doing. */
    enum class State {
        Idle,      ///< Nothing under way.
        Loading,   ///< The list was asked for.
        Removing   ///< A removal is under way (codes, then the list, then the keys).
    };
    Q_ENUM(State)

    /**
     * @brief Builds the controller.
     * @param session The per-login session state (account, keys, this device's id).
     * @param messageController Where device-list and backup-code answers come from.
     * @param socketManager The connection.
     * @param parent Qt parent.
     */
    DevicesController(session::ClientSession* session, MessageController* messageController,
                      network::SocketManager* socketManager, QObject* parent = nullptr);

    /** @brief Connects the frames it listens to. Call once. */
    void connectSignals();

    /** @return The ids on the account's verified device list; empty while none was verified this login. */
    QStringList deviceIds() const;

    /**
     * @brief Sets how a marker reaches the account's other devices (DmMessageController::sendOwnControl).
     * @param sender Sends the marker; returns whether it could be sealed.
     */
    void setOwnControlSender(std::function<bool(const QString&)> sender);
    /**
     * @brief How a removal's new pair is wrapped for its codes (DmIdentityController::codeMaterial()).
     * @param material Gives the material for a pair; nothing when it cannot be made.
     */
    void setCodeMaterialSource(std::function<std::optional<network::CodeWraps::Material>(const network::AccountKeys::Keys&)> material) {
        codeMaterial_ = std::move(material);
    }

    /** @return The devices, this one first, then by name. Empty until the list was seen this login. */
    QList<Device> devices() const;

    /** @return The most devices the server allows (DEVICE_HELLO maxDevices), 5 until known. */
    int maxDevices() const { return maxDevices_; }

    /** @brief Sets maxDevices(); from DmIdentityController::maxDevices() once the server said. */
    void setMaxDevices(int max);

    /** @return Whether another device may be linked (fewer than maxDevices()). */
    bool canLinkMore() const;

    /** @return What is under way. */
    State state() const { return state_; }

    /**
     * @return The device a removal under way is taking off the list (or whose codes are made again after
     *         it went: codesCleared); empty while none is.
     */
    QString removingDeviceId() const { return removing_.isEmpty() ? reissueFor_ : removing_; }

    /** @return Whether that removal makes room for this device on a full list (17d-3, completeRemoval()). */
    bool removingToMakeRoom() const { return roomMade_ && !removingDeviceId().isEmpty(); }

    /** @brief Forgets everything of the login that ended (list, removal under way). Call on logout. */
    void resetPending();

public slots:
    /** @brief Asks the server for the account's list (with last-active times); devicesChanged() follows. */
    void refresh();

    /**
     * @brief Renames a device of the account, here and on the account's other devices.
     * @param deviceId The device (this one or another listed one).
     * @param name The new name; cleaned (trimmed, no control characters, at most 64 characters).
     * @return false when the device is not listed, or the name could not be kept; failed("rename", ...) says why.
     */
    bool rename(const QString& deviceId, const QString& name);

    /**
     * @brief Removes another device from the account.
     *
     * Steps: new backup codes with @p credential (WRONG_PASSWORD ends it here,
     * nothing removed), the list published without the device, new account
     * keys to the remaining devices. removed() at the end, or failed("remove", why).
     *
     * @param deviceId A listed device other than this one.
     * @param credential The current password's credential, as BACKUP_REGENERATE takes it
     *        (SocketManager::sendBackupCodeRegenerate()).
     * @return false when it cannot start (busy, this device, not listed, not linked); failed() says why.
     */
    bool remove(const QString& deviceId, const QString& credential);

    /**
     * @brief The rest of a removal for a device a recovery already took off the list to make room (17d-3).
     *
     * The removed device knew the code key, which opens the keyring wrap:
     * a new pair (new SK and CK), new codes with @p credential wrapping it
     * (BACKUP_REGENERATE; the codes page follows), the pair kept, then sent
     * to the other devices. removed() at the end, or failed("remove", why):
     * WRONG_PASSWORD leaves everything as it was, to be tried again.
     *
     * @param deviceId The device taken off; no longer on the list.
     * @param credential The password's credential.
     * @return false when it cannot start; failed() says why.
     */
    bool completeRemoval(const QString& deviceId, const QString& credential);

    /**
     * @brief Another device of the account named a device (its device-name marker).
     * @param deviceId The device.
     * @param name Its name, cleaned.
     */
    void onOwnDeviceNamed(const QString& deviceId, const QString& name);

    /** @brief A device was linked here (LinkController): its name and platform are kept. */
    void noteLinkedDevice(const QString& deviceId, const QString& name, const QString& platform);
    /**
     * @brief Another own device lacks the sync key of @p version (keys-need marker): the pair goes to it with that SK.
     *
     * Once per version a connection; only to a listed device, only when this one holds that SK. When it
     * holds none of it though it is past that version, a keys-none marker answers instead (17d-3).
     * @return Whether the keys went.
     */
    bool answerKeysNeed(const QString& deviceId, quint32 version);

signals:
    /** @brief devices() changed: a new list, a name, a last-active time. */
    void devicesChanged();

    /** @brief state() changed. */
    void stateChanged(synapsys::controller::DevicesController::State state);

    /**
     * @brief A rename was kept here and sent to the account's other devices.
     * @param deviceId The device.
     * @param name Its name, as kept.
     */
    void renamed(const QString& deviceId, const QString& name);

    /**
     * @brief A removal went through: the device is off the list, and the remaining devices have new keys.
     * @param deviceId The device removed.
     */
    void removed(const QString& deviceId);

    /**
     * @brief Something could not be done.
     * @param action "refresh", "rename" or "remove".
     * @param error A code: BUSY, NOT_LINKED, THIS_DEVICE, NOT_LISTED, NO_CREDENTIAL, WRONG_PASSWORD (or the
     *        server's translated text for a refused code regeneration), STALE_VERSION, NOT_ALLOWED,
     *        BAD_SIGNATURE, WRITE_FAILED, or the server's code.
     */
    void failed(const QString& action, const QString& error);

private:
    /** @brief Answers to the list fetch, its publication, and the LIST_CHANGED push. */
    void onDeviceFrame(quint32 magic, const QJsonObject& obj);

    /** @brief The codes were made anew: the new pair they wrap is kept. */
    void installNext();
    /** @brief The codes were made anew: the list without the device goes now. */
    void publishWithout();

    /**
     * @brief The list without the device was taken: new account keys, and done.
     * @param codesCleared The server dropped the codes on file, which the removed device had made: made again.
     */
    void finishRemoval(bool codesCleared = false);

    /** @brief The codes made again after codesCleared were answered: the removal's password goes. */
    void endReissue();

    /** @brief Ends a removal, saying why. */
    void failRemoval(const QString& error);

    /** @brief Sends the account keys again, once a connection, while a remaining device has not acknowledged them. */
    void resendUnackedKeys();

    /** @brief Sets state() and says so. */
    void setState(State state);

    session::ClientSession* session_;
    MessageController* messageController_;
    network::SocketManager* socketManager_;

    /** @brief See setOwnControlSender(). */
    std::function<bool(const QString&)> ownControlSender_;

    /** @brief The account's list as last verified this login. */
    std::optional<network::DeviceList> list_;

    /** @brief When each device was last seen, from the server. */
    QHash<QString, qint64> lastActive_;

    /** @brief See maxDevices(). */
    int maxDevices_ = network::DeviceList::kMaxDevices;

    /** @brief See state(). */
    State state_ = State::Idle;

    /** @brief The device being removed, and the list published without it. */
    QString removing_;
    std::optional<network::DeviceList> publishing_;

    /** @brief The removal's list was refused as stale once already: the next refusal ends it. */
    bool retriedStale_ = false;

    /** @brief The account keys went again on this connection (resendUnackedKeys()). */
    bool keysResent_ = false;

    /** @brief The credential of the removal, until the list is taken (codesCleared may want it again); wiped then. */
    QString credential_;
    /** @brief The removal makes room for this device (completeRemoval()): the codes page says so. */
    bool roomMade_ = false;
    /** @brief The codes are made again over the held pair, as the new one could not be kept (then failed). */
    bool rewrapping_ = false;
    /** @brief The removed device whose codes are made again after the list went (codesCleared). */
    QString reissueFor_;
    /** @brief The pair the removal makes, wrapped by its codes; installed once they are taken. */
    network::AccountKeys::Keys next_;
    /** @brief next_ is stored: a removal that fails after it hands it to every listed device all the same. */
    bool nextInstalled_ = false;
    /** @brief See setCodeMaterialSource(). */
    std::function<std::optional<network::CodeWraps::Material>(const network::AccountKeys::Keys&)> codeMaterial_;
    /** @brief SK versions answered on this connection (answerKeysNeed()). */
    QSet<quint32> keysAnswered_;

    /** @brief The fetch this controller asked for; another's answer is still read when it is ours to read. */
    bool fetching_ = false;
};

} // namespace synapsys::controller
