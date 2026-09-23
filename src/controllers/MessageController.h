/**
 * @file MessageController.h
 * @brief Declares the MessageController class responsible for processing server messages.
 * @author SashexSRB
 *
 * MessageController parses incoming network payloads, interprets protocol
 * responses based on magic identifiers, and emits Qt signals so other
 * components (such as the UI or networking controller) can react
 * appropriately.
 *
 * It also maintains a cache of user profile pictures for use in the
 * message display model.
 */

#pragma once

#include "src/model/User.h"
#include "src/model/Message.h"
#include "src/utils/DmRatchet.h"
#include "src/network/SecureProtocol.h"
#include <QObject>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QStringList>

using synapsys::model::User;
using synapsys::model::Message;

class UiMessageModel;
class QListView;
class QStandardItem;

namespace synapsys::controller {
    /**
     * @class MessageController
     * @brief Processes incoming server messages and dispatches application events.
     *
     * This class receives decoded network payloads from the networking layer
     * and interprets them according to the secure protocol message types.
     * Depending on the message type, it emits signals describing authentication
     * results, chat messages, user updates, or system events.
     *
     * The handler also maintains a cache mapping usernames to profile pictures
     * so message views can render avatars efficiently.
     */
    class MessageController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Constructs a MessageController instance.
         *
         * Initializes the handler with references to UI models used to
         * display messages and users.
         *
         * @param messageModel Model responsible for storing chat messages.
         * @param listMessages List view displaying chat messages.
         * @param parent Optional QObject parent.
         */
        explicit MessageController(
            UiMessageModel* messageModel,
            QListView* listMessages,
            QObject* parent = nullptr
        );

        /**
         * @brief Retrieves the cached profile picture for a user.
         *
         * @param username Username to look up.
         * @return Profile picture identifier or an empty string if none exists.
         */
        QString getProfilePicture(const QString& username) const;

        /**
         * @brief Sets the currently active channel identifier.
         *
         * Used to filter incoming messages so only relevant messages are
         * forwarded to the UI.
         *
         * @param id Channel identifier as a string.
         */
        void setCurrentChannelId(const QString& id) { currentChannelId = id; }

        uint32_t getChannelKey(const QString& channelId) const {
            return channelKeys.value(channelId, 0);
        }

        /** @brief Decrypts and displays a chat message, scrolling the view to it. */
        void displayChatMessage(const Message& msg);

        /**
         * @brief Decrypts and displays a full page of channel history in one go.
         *
         * Unlike calling displayChatMessage() per message, this decrypts each
         * message first and then replaces the model contents in a single
         * update, avoiding one model-insert + one view-scroll per message.
         */
        void displayChatHistory(const QVector<Message>& messages);

        /**
         * @brief Updates the internal profile picture cache.
         *
         * @param user User whose profile picture should be cached.
         */
        void updateProfilePictureCache(const User& user);

        /**
         * @brief Converts server error codes to human-readable messages.
         *
         * @param codeOrMsg Server error code or message.
         * @return Human-readable error message.
         */
        QString getErrorMessage(const QString& codeOrMsg);

    public slots:
        /**
         * @brief Processes an incoming network message.
         *
         * Parses the raw payload as JSON and dispatches logic depending on
         * the protocol magic value. Signals are emitted for the relevant
         * application events.
         *
         * @param rawData Raw JSON payload received from the server.
         * @param magic Protocol message identifier describing the payload type.
         */
        void processMessage(const QByteArray& rawData, quint32 magic);

    signals:
        /**
         * @brief Emitted when authentication succeeds.
         *
         * @param user Authenticated user object.
         */
        void loginSuccessful(const User& user);

        /**
         * @brief Emitted when authentication fails.
         *
         * @param error Error message describing the failure.
         */
        void loginFailed(const QString& error);

        /**
         * @brief Emitted when registration succeeds.
         *
         * @param user Newly registered user.
         */
        void registerSuccessful(const User& user, const QString& accountId, const QStringList& backupCodes);

        /**
         * @brief Emitted when registration fails.
         *
         * @param error Error message describing the failure.
         */
        void registerFailed(const QString& error);

        /**
         * @brief Emitted when a user profile update succeeds.
         *
         * @param user Updated user object.
         */
        void updateSuccessful(const User& user);

        /**
         * @brief Emitted when a user profile update fails.
         *
         * @param error Error message describing the failure.
         */
        void updateFailed(const QString& error);

        /**
         * @brief Emitted when a logout or forced disconnect occurs.
         *
         * @param message Logout reason or informational message.
         */
        void logoutReceived(const QString& message);

        /**
         * @brief Emitted when server is unreachable.
         *
         * @param message Informational message.
         */
        void serverUnreachable(const QString& message);

        /**
         * @brief Emitted when a new chat message is received.
         *
         * @param message Chat message object.
         */
        void chatMessageReceived(const Message& message);

        /**
         * @brief Emitted when a channel history response is received.
         *
         * @param channelId Identifier of the channel whose history was returned.
         * @param messages Vector containing the historical messages.
         */
        void channelHistoryReceived(const QString &channelId, const QVector<Message> &messages);

        /**
         * @brief Emitted when the user list changes.
         *
         * @param users JSON object containing updated user status information.
         */
        void userListUpdated(const QJsonObject& users);

        /**
         * @brief Emitted when the roster names avatars this client does not hold.
         *
         * Wired to SocketManager::requestAvatars by whoever owns both. The
         * roster carries a content hash per user instead of the image; these
         * are the hashes with nothing behind them yet.
         */
        void avatarsNeeded(const QStringList& hashes);


        /**
         * @brief Emitted when a system message is received.
         *
         * @param message System notification text.
         */
        void systemMessageReceived(const QString& message);

        void serverBroadcastReceived(const QString& message);

        /**
         * @brief Emitted when the server returns channel ID mappings.
         *
         * Temporary client IDs are mapped to persistent server IDs.
         *
         * @param mappings Map of temporary channel IDs to real channel IDs.
         */
        void channelMappingsReceived(const QHash<QString, uint64_t>& mappings);

        /**
         * @brief Emitted when the initial channel structure is loaded.
         *
         * @param channelsArray JSON array describing categories and channels.
         */
        void channelsLoaded(const QJsonArray &channelsArray);

        void recoverySuccessful();
        void recoveryFailed(const QString& error);

        /**
         * @brief A fresh set of backup codes was issued.
         *
         * Shown to the user once and used to rewrite the vault's backup wraps;
         * the server keeps only Argon2 hashes, so there is no second chance to
         * read them.
         */
        void backupCodesRegenerated(const QStringList& backupCodes);

        /** @brief Regeneration was refused. The old codes are still valid. */
        void backupCodeRegenerationFailed(const QString& error);

        void messageEdited(const QString& messageId, const QString& newContent, const QString& channelId);
        void messageDeleted(const QString& messageId, const QString& channelId, bool hard);

        void olderMessagesReceived(const QString& channelId, const QVector<Message>& messages, bool hasMore);

        void userManagementActionResult(bool success, const QString& action, const QString& userId, const QString& error);
        void forcedDisconnectReceived(const QString& reasonCode);

        void typingStatusChanged(const QString& channelId, const QString& username, bool isTyping);

        void prekeyBundleReceived(const QString& userId, const QByteArray& dhPublicKey,
                               const QByteArray& signPublicKey, const QByteArray& spkPublicKey,
                               const QByteArray& spkSignature, qint64 spkKeyId,
                               bool hasOpk, const QByteArray& opkPublicKey, qint64 opkKeyId,
                               qint64 timestampMs, const QByteArray& serverSignature);
        void prekeyBundleFailed(const QString& userId, const QString& error);

        void dmIdentityReceived(const QString& userId, const QByteArray& dhPublicKey,
                                 const QByteArray& signPublicKey, qint64 timestampMs,
                                 const QByteArray& serverSignature);
        void dmIdentityFailed(const QString& userId, const QString& error);

        void prekeyCountReceived(int count);

        void dmMessageReceived(const QString& fromUserId, const crypto::DmRatchet::Header& header,
                            const QByteArray& ciphertext,
                            const QByteArray& nonce, qint64 timestampMs);
        void dmMessageRejected(const QString& toUserId, const QString& reason);

        void dmRequestReceived(const QString& fromUserId, const QByteArray& ephemeralPublicKey,
                        qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool ephemeral);
        void dmRequestAccepted(const QString& fromUserId);
        void dmRequestRejected(const QString& fromUserId);
        void dmSessionEnded(const QString& fromUserId);

        void dmMessageEditReceived(const QString& fromUserId, const QString& messageId,
                            const crypto::DmRatchet::Header& header,
                            const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs);
        void dmMessageDeleteReceived(const QString& fromUserId, const QString& messageId);
        void bulkMessagesChanged(const QString& channelId);

    private:
        /**
         * @brief Inserts a username/profile-picture pair into the cache if both are valid.
         *
         * Shared by updateProfilePictureCache() and the bulk user-list update
         * handler so there is a single place that owns cache-write logic.
         *
         * @param username Username to cache.
         * @param profilePicture Profile picture identifier to associate with the user.
         */
        void cacheProfilePicture(const QString& username, const QString& profilePicture);

        // --- Per-message-type handlers, dispatched from processMessage(). ---
        // Each corresponds to one (or a shared pair of) magic value(s) from
        // the original switch statement; splitting them out keeps
        // processMessage() a short dispatcher and makes each protocol
        // response independently readable/testable.

        void handleLoginResponse(const QJsonObject& obj);
        void handleRegisterResponse(const QJsonObject& obj);
        void handleUpdateResponse(const QJsonObject& obj);
        void handleRecoveryResponse(const QJsonObject& obj);
        void handleBackupRegenerateResponse(const QJsonObject& obj);
        void handleChatMessage(const QJsonObject& obj);
        void handleMessageEditBroadcast(const QJsonObject& obj);
        void handleMessageDeleteBroadcast(const QJsonObject& obj);
        void handleChannelHistory(const QJsonObject& obj);
        void handleUserStatusUpdate(const QJsonObject& obj);
        void handleUserListUpdate(const QJsonObject& obj);
        void handleAvatarResponse(const QJsonObject& obj);

        /**
         * @brief Emits the last roster with every avatar this client can supply.
         *
         * The roster arrives naming avatars by hash. Everything downstream -
         * the users tree, the message delegate, the picture cache - still works
         * in base64, so the images are pasted back in here, from the on-disk
         * store, and nothing below this point had to learn about hashes.
         *
         * Called again when a fetch lands, which is what makes a picture appear
         * without waiting for the next presence change.
         */
        void emitResolvedUserList();
        void handleChannelResponse(const QJsonObject& obj);
        void handleUserManagementActionResponse(const QJsonObject& obj);
        void handleTypingIndicator(const QJsonObject& obj);
        void handleSystemMessage(const QJsonObject& obj);
        void handleServerBroadcast(const QJsonObject& obj);
        void handleLogout(const QByteArray& rawData);
        void handleServerUnreachable(const QByteArray& rawData);
        void handleForcedDisconnect(const QJsonObject& obj);
        void handleUnhandledMagic(quint32 magic, const QJsonObject& obj);
        void handlePrekeyBundleResponse(const QJsonObject& obj);
        void handleDmIdentityResponse(const QJsonObject& obj);
        void handleHandshakeInit(const QJsonObject& obj);
        void handlePrekeyCountResponse(const QJsonObject& obj);
        void handleDmMessageReceive(const QJsonObject& obj);
        void handleDmMessageSendResponse(const QJsonObject& obj);
        void handleDmRequest(const QJsonObject& obj);
        void handleDmRequestAccept(const QJsonObject& obj);
        void handleDmRequestReject(const QJsonObject& obj);
        void handleDmSessionEnd(const QJsonObject& obj);
        void handleDmMessageEditReceive(const QJsonObject& obj);
        void handleDmMessageDeleteReceive(const QJsonObject& obj);
        void handleBulkMessagesBroadcast(const QJsonObject& obj);

        /** @brief Shared decrypt step used by both displayChatMessage() and displayChatHistory(). */
        Message decryptForDisplay(const Message& msg) const;

        /** @brief Model storing chat messages displayed in the UI. */
        UiMessageModel* messageModel;

        /** @brief View displaying the message model. */
        QListView* listMessages;

        /** @brief Cache mapping usernames to profile picture identifiers. */
        QMap<QString, QString> profilePictureCache;

        /** @brief Identifier of the currently active channel. */
        QString currentChannelId;

        /** @brief Per-channel NCCrypt keys received at login. channelId → key */
        QHash<QString, uint32_t> channelKeys;

        /**
         * @brief The roster as it arrived, before avatars were pasted back in.
         *
         * Kept so a fetch that lands between presence changes can be shown
         * immediately instead of at the next one.
         */
        QJsonObject lastUserList;

        /**
         * @brief Avatar hashes already asked for on this connection.
         *
         * The stop condition. A hash the server has no row for is answered with
         * silence, and without this the next roster would ask for it again, and
         * the one after that.
         */
        QSet<QString> requestedAvatars;
    };

}