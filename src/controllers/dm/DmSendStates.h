/**
 * @file DmSendStates.h
 * @brief Where each send to a linked server's person stands (queued, delivered, refused, expired), kept and shown.
 * @author SashexSRB
 */
#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

#include "src/network/wire/DmWire.h"

class QTimer;

namespace synapsys::controller {

class DmMessageController;

/** The send states of the account's remote sends and their Retry; one part of DmMessageController, reached by its sendStates(). */
class DmSendStates : public QObject {
    Q_OBJECT
public:
    explicit DmSendStates(DmMessageController& owner);

    /** @return The file the account's send states are kept in. */
    static QString path(const QString& accountId);

    /** @brief Where each send stands, by its send id. */
    const dmwire::SendStates& entries() const { return states_; }

    /** @brief Retry under a refused or expired message: sealed again with the same message id and a new send id. @return Whether it went. */
    bool retry(const QString& peerUserId, const QString& messageId);

    /** @brief Puts what is known of the sends to @p peerUserId into the open conversation's rows. */
    void show(const QString& peerUserId);

    /** @brief Reads the account's kept send states back, once its vault is open. */
    void load();

    /** @brief Writes what is pending and forgets every send state (sign-out). */
    void forget();

    /** @brief Moves first messages kept for addresses nobody was found at along their lifecycle (plexusui::unansweredState()). */
    void tickUnanswered();

    /** @brief Forgets every send followed to @p peerUserId (a request canceled). */
    void forgetPeer(const QString& peerUserId);

    /** @brief The home server queued a remote send (SEND_RESPONSE {queued, sendId}). */
    void onSendQueued(const QString& sendId);

    /** @brief The home server refused a remote send outright (SEND_RESPONSE or Magic::Error naming its send id). */
    void onSendRefused(const QString& sendId, const QString& error);

    /** @brief A frame to a linked server's person was refused without a send id: a request carrying their first message is that message's. */
    void onPlexusRefused(const QString& peerUserId, const QString& code);

    /** @brief Magic::PlexusDmStatus: a remote send was delivered, expired or refused. */
    void onPlexusStatus(const synapsys::controller::dmwire::Status& status);

signals:
    /** @brief A send to someone on a linked server changed state; @p messageId empty for a control, @p state an int of dmwire::SendState. */
    void changed(const QString& peerUserId, const QString& messageId, int state);

private:
    friend class DmMessageController;

    /** @brief Records a send's state and tells the message model and whoever listens. */
    void note(const QString& sendId, dmwire::SendState state, const QString& error = QString(), const QString& peer = QString(),
              bool named = true);

    /** @brief A first message sent with its requests: queued, and the requests' refusals are its own. */
    void queueFirst(const QString& sendId, const QString& peer, const QString& messageId, bool edit = false);

    /** @brief Kept here instead of sent, for an address nobody was found at: refused as NO_DM_SESSION; nothing for an empty @p carries. */
    void refuseHere(const QString& peer, const QString& carries, bool edit);

    /** @brief Keeps the words of a remote send for a resend while its conversation is not open; a few, in memory only. */
    void keepText(const QString& messageId, const QString& body);

    /** @brief Writes the send states now (sealed under the master key; only conversations that keep history). */
    void save();

    DmMessageController& owner_;
    dmwire::SendStates states_;
    QHash<QString, QString> firstSendIds_;   ///< Peer -> the send id of the first message its requests carried.
    QSet<QString> autoResent_;               ///< Messages sent once more by themselves after DEVICES_CHANGED.
    QHash<QString, QString> remoteTexts_;    ///< Message id -> words of a recent remote send (resend source).
    QString account_;                        ///< Whose send states states_ holds; empty before load().
    QTimer* save_ = nullptr;                 ///< Writes them a moment after a change.
    QTimer* unansweredTick_ = nullptr;       ///< tickUnanswered() hourly.
};

}
