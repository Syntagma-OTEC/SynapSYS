/**
 * @file DmOwnDevices.h
 * @brief What travels between one's own devices: controls addressed to oneself and the sync log's messages.
 * @author SashexSRB
 */
#pragma once

#include <QObject>
#include <optional>

#include "src/store/dm/DmHistoryStore.h"

namespace synapsys::controller {

class DmMessageController;

/** The account's other devices' controls and synced history; one part of DmMessageController, reached by its ownDevices(). */
class DmOwnDevices : public QObject {
    Q_OBJECT
public:
    explicit DmOwnDevices(DmMessageController& owner) : owner_(owner) {}

    /** @brief Sends a marker to one's own other devices only. @return false if it could not be sealed; true too with no other device. */
    bool send(const QString& marker);

    /** @brief A message another device of the account kept, read from the sync log or a sibling. */
    struct SyncedMessage {
        QString id;
        bool own = false;         ///< Written by this account (else by the peer).
        QString body;
        qint64 timestampMs = 0;
    };

    /** @brief Adds the messages this device lacks to a kept conversation where their time puts them; never unread. @return How many. */
    int adoptMessages(const QString& peerUserId, const QList<SyncedMessage>& messages);

    /** @brief An edit another device kept: the stored message takes the text. @return Whether it was there. */
    bool adoptEdit(const QString& peerUserId, const QString& messageId, const QString& body);

    /** @brief A deletion another device kept: the stored message goes. @return Whether it was there. */
    bool adoptRemoval(const QString& peerUserId, const QString& messageId);

    /** @brief A pin another device set or took off (@p pinnedAtMs 0): stored, and the pins redrawn. */
    bool adoptPin(const QString& peerUserId, const QString& messageId, qint64 pinnedAtMs, const QString& pinnedBy);

signals:
    /** @brief Another device of one's own says a request to a linked server's person went (or ended). */
    void remotePendingElsewhere(const QString& peerUserId, bool pending);

    /** @brief Another own device canceled the request it sent to @p peerUserId. */
    void requestCanceledElsewhere(const QString& peerUserId);

    /** @brief Another device of one's own answered @p peerUserId's request. */
    void requestAnsweredElsewhere(const QString& peerUserId, bool accepted);

    /** @brief Another device of one's own named a device of the account (@p name cleaned). */
    void deviceNamed(const QString& deviceId, const QString& name);

    /** @brief Another device of one's own sent the account keys: @p stored taken, @p ringGrew an SK came this device lacked. */
    void accountKeysReceived(bool stored, bool ringGrew);

    /** @brief Messages from the sync log went into a conversation's history, perhaps between older ones. */
    void historyMerged(const QString& peerUserId);

    /** @brief Another own device's head in the sync log (sync-head control). */
    void syncHeadReceived(const QString& deviceId, quint64 counter, const QByteArray& hash);

    /** @brief Another own device lacks the sync key of @p version (keys-need marker). */
    void keysNeeded(const QString& deviceId, quint32 version);

    /** @brief Another device of one's own holds no SK of @p version either (its keys-none marker). */
    void keysAbsent(const QString& deviceId, quint32 version);

private:
    friend class DmMessageController;

    /** @brief Acts on a marker another device of one's own (@p fromDeviceId) sent to oneself. */
    void onControl(const QString& body, const QString& fromDeviceId);

    /** @return A stored message of the conversation; none when it is not there or the history cannot be read. */
    std::optional<network::DmHistoryStore::MessageRecord> stored(const QString& peerUserId, const QString& messageId) const;

    DmMessageController& owner_;
};

}
