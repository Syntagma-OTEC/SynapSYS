/**
 * @file DmOutgoingRequests.h
 * @brief Requests this account sent until they are answered, with a linked server's first message and friend requests.
 * @author SashexSRB
 */
#pragma once

#include <QByteArray>
#include <QHash>
#include <QSet>

#include "src/controllers/dm/DmMessageHooks.h"
#include "src/crypto/DmHandshakeService.h"
#include "src/network/wire/DmWire.h"

namespace synapsys::controller {

class DmSessionController;

/** The requests out to people; one part of DmSessionController, reached by its outgoing(), emitting through its signals. */
class DmOutgoingRequests : public DmFirstMessageHooks {
public:
    explicit DmOutgoingRequests(DmSessionController& owner) : owner_(owner) {}

    /** @brief The users list's "Send Direct Message": the conversation if there is one, else a request (a lookup on a linked server). */
    void requestStartDm(const QString& peerKey, const QString& username);

    /** @brief Fetches the peer's bundle and sends a DM request; @p ephemeral asks for no history. */
    void startDmRequest(const QString& targetUserId, bool ephemeral);

    /** @brief A friend request to someone here with no conversation: sessions made at once, friendFirstReady() says it may go first (no row). */
    void startFriendRequest(const QString& peerKey, const QByteArray& linkFp = QByteArray());

    /** @return Whether a conversation with @p peer is agreed here: one exists and no request to them is still out. */
    bool conversationAgreed(const QString& peer);

    /** @return Whether the request out to @p peer is a friend request's, waiting without a row. */
    bool quietRequestTo(const QString& peer);

    /** @return Whether a request this account sent to @p peerUserId is still out here (not accepted, not canceled). */
    bool outgoingRequestHere(const QString& peerUserId);

    /** @return Whether a request to @p peer on a linked server went with its first message and is not answered yet ("Request sent"). */
    bool requestOutstanding(const QString& peer);

    /** @brief Cancels a request this account sent once the user says so ("Cancel request?"). */
    void askCancelRequest(const QString& peerUserId);

    /** @brief The same without the question: the server told when anything reached it, everything kept goes, one's other devices told. */
    void cancelRequest(const QString& peerUserId);

    /** @brief Another own device canceled its request to @p peerUserId ("request-canceled:"): dropped here, nothing sent. */
    void takeCanceledElsewhere(const QString& peerUserId) {
        if (outgoingRequestHere(peerUserId)) dropOutgoingRequest(peerUserId);
    }

    /** @brief Another own device's request to a linked server's person went (@p pending) or ended: shown the same here. */
    void takeRemotePendingElsewhere(const QString& peer, bool pending);

    // DmFirstMessageHooks, documented there.
    bool awaitingFirst(const QString& peer) override;
    bool sendRemoteFirst(const QString& peer, const QJsonObject& first) override;
    bool keepFirstHere(const QString& peer) override;
    bool reopenFirst(const QString& peer) override;

private:
    friend class DmSessionController;
    friend class DmRemoteLookup;

    /** @brief A request we sent, held until the peer accepts it. */
    struct Request {
        /** @brief One device's: the session key, held until the accept confirms, and its signed prekey for the ratchet's first step. */
        struct Part {
            QByteArray sessionKey;
            QByteArray peerSpkPublicKey;
        };

        /** @brief What a request to a device on a linked server sends with the first message. */
        struct RemotePart {
            QByteArray ephemeralPublicKey;
            qint64 spkKeyId = 0;
            bool hasOpk = false;
            qint64 opkKeyId = 0;
        };

        QHash<QString, Part> parts;             ///< One per device of the person that was asked, by device id.
        bool ephemeral = false;                 ///< Whether we asked for no history.
        bool remote = false;                    ///< Sessions stored at once (a linked server's person, a friend request).
        bool firstSent = false;                 ///< Its requests went, with the first message.
        QHash<QString, RemotePart> remoteParts; ///< By device id, until the first message goes.
        bool quiet = false;                     ///< A friend request's: no row while it waits.
    };

    /** @brief A new conversation's verified bundle: the person is asked once per device of theirs. */
    void sendRequest(const dmwire::Bundle& bundle, const network::DmHandshakeService::VerifiedBundle& verified, bool ephemeral);

    /** @brief The peer accepted: the sessions with every device asked are kept. */
    void onAccepted(const QString& fromUserId);

    /** @brief The peer declined, or one device of theirs could not answer ("KEYS"). */
    void onRejected(const QString& fromUserId, const QString& fromDeviceId, const QString& reason);

    /** @brief Another own device's request was accepted: the conversation starts here (plexuspeople::acceptWithoutRequestHere). */
    void adoptAcceptElsewhere(const QString& peer);

    /** @brief Drops a request this account sent, on this device only: keys zeroed, stores, row. */
    void dropOutgoingRequest(const QString& peerUserId);

    /** @brief Forgets the request out to @p peerUserId held in memory, its keys zeroed. */
    void wipe(const QString& peerUserId);

    /** @brief Forgets every request held in memory, keys zeroed (logout). */
    void clear();

    /** @brief A found lookup: the person's keys checked and pinned, sessions with their devices made. */
    void setUpRemote(const dmwire::Bundle& bundle, bool quiet = false);

    /** @brief A lookup found nobody at @p name on @p alias: the same pending conversation, its first message kept here. */
    void setUpUnanswered(const QString& name, const QString& alias);

    /** @brief Keeps a linked server's person's request without sessions (@p sent: its first message went) and its Pending row. */
    bool keepRemote(const QString& peer, bool sent);

    /** @brief Sessions for a friend request to someone on this server, made from a verified bundle. */
    void setUpLocalFirst(const dmwire::Bundle& bundle, const network::DmHandshakeService::VerifiedBundle& verified);

    /** @brief One stored session per device and the request kept waiting for its first message; throws when none. */
    void makeSessions(const dmwire::Bundle& bundle, const network::DmHandshakeService::VerifiedBundle& verified, bool quiet, bool oneTime);

    /** @brief Stores the device requests beside the first message's state; throws when it cannot. */
    void keepFirst(const QString& peer, const QHash<QString, Request::RemotePart>& parts, bool sent, bool quiet);

    /** @return The kept device requests whose sessions are still held. */
    QHash<QString, Request::RemotePart> loadFirst(const QString& peer, bool* sent, bool* quiet = nullptr) const;

    /** @return The request out to @p peer, read back from disk if made before a restart; none when there is none. */
    Request* find(const QString& peer);

    /** @brief A friend request's bundle could not be had or used: friendFirstFailed() with @p error. */
    void friendFailed(const QString& peer, const QString& error);

    /** @brief Keeps a contact link's identity fingerprint for a friend request's lookup or bundle (none: forgotten). */
    void pinFriend(const QString& key, const QByteArray& linkFp);

    DmSessionController& owner_;

    /** @brief Requests we sent, awaiting the peer's answer. */
    QHash<QString, Request> pending_;

    /** @brief When this device canceled a request, by peer: an accept crossing the cancel is not taken. */
    QHash<QString, qint64> canceledAt_;

    /** @brief People on this server a friend request is being set up for: their bundle is for that. */
    QSet<QString> friendFirst_;

    /** @brief A contact link's identity fingerprint per friend request being set up (by user id, or tag/name). */
    QHash<QString, QByteArray> friendPins_;
};

}
