/**
 * @file DmMessageController.h
 * @brief Owns DM message content: send, receive, edit, delete.
 * @author SashexSRB
 *
 * Encrypts, decrypts and relays DM content, keeps local history in step with
 * it, whether on disk or in ClientSession's ephemeral cache, and updates the
 * message list when the affected peer is the one on screen.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QByteArray>

#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/DmRatchet.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

class MessageController;
class UiController;

/**
 * @class DmMessageController
 * @brief Sends/receives/edits/deletes DM message content.
 */
class DmMessageController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Builds the controller.
     * @param session The per-login session state.
     * @param messageController Parses server frames and emits application events.
     * @param uiController Manages page switching and the UI models.
     * @param socketManager The connection to the server.
     * @param prompts How the user is asked questions.
     * @param parent Qt parent object.
     */
    explicit DmMessageController(
        session::ClientSession* session,
        MessageController*      messageController,
        UiController*           uiController,
        network::SocketManager* socketManager,
        ui::IUserPrompts*       prompts,
        QObject*                parent = nullptr
    );

    /** @brief Connects MessageController's message signals. Call once. */
    void connectSignals();

    /**
     * @brief Whether a conversation is ephemeral, kept in memory only.
     * @param peerUserId The other participant.
     * @return true for an ephemeral one.
     */
    bool isEphemeral(const QString& peerUserId) const;

public slots:
    /**
     * @brief Seals and sends one direct message.
     * @param toUserId The recipient.
     * @param plaintext The text to send.
     * @return false if it could not be sent; the user has been told.
     */
    bool sendDmMessage(const QString& toUserId, const QString& plaintext);

    /**
     * @brief Seals and sends an edit of a direct message.
     * @param toUserId The recipient.
     * @param messageId The message to edit.
     * @param newPlaintext The replacement text.
     */
    void sendDmMessageEdit(const QString& toUserId, const QString& messageId, const QString& newPlaintext);

    /**
     * @brief Deletes a direct message for both sides.
     * @param toUserId The recipient.
     * @param messageId The message to delete.
     */
    void sendDmMessageDelete(const QString& toUserId, const QString& messageId);

signals:
    /**
     * @brief The conversation list's preview for this peer should update.
     * @param peerUserId The conversation that changed.
     * @param preview The text to show under its name.
     * @param markUnread Whether the row should be marked unread.
     */
    void lastMessagePreviewChanged(const QString& peerUserId, const QString& preview, bool markUnread);

    /**
     * @brief A direct message arrived that nobody is looking at.
     * @param fromUserId Who sent it.
     * @param displayName Their name.
     */
    void directMessageArrived(const QString& fromUserId, const QString& displayName);

    /**
     * @brief This peer's session may have changed; re-check the composer.
     * @param peerUserId The conversation affected.
     */
    void composerRefreshNeeded(const QString& peerUserId);

private slots:
    /**
     * @brief Opens and displays one incoming direct message.
     * @param fromUserId The sender.
     * @param header The ratchet header it arrived with.
     * @param ciphertext The sealed text.
     * @param nonce The nonce it was sealed with.
     * @param timestampMs When it was sent.
     */
    void onDmMessageReceived(const QString& fromUserId, const crypto::DmRatchet::Header& header,
                                const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs);

    /**
     * @brief Reports a message the server would not deliver.
     * @param toUserId The intended recipient.
     * @param reason Why it was refused.
     */
    void onDmMessageRejected(const QString& toUserId, const QString& reason);

    /**
     * @brief Applies an incoming edit of a direct message.
     * @param fromUserId The sender.
     * @param messageId The message being edited.
     * @param header The ratchet header it arrived with.
     * @param ciphertext The newly sealed text.
     * @param nonce The nonce it was sealed with.
     * @param timestampMs When the edit was made.
     */
    void onDmMessageEditReceived(const QString& fromUserId, const QString& messageId,
                                const crypto::DmRatchet::Header& header,
                                const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs);

    /**
     * @brief Applies an incoming deletion of a direct message.
     * @param fromUserId The sender.
     * @param messageId The message to delete.
     */
    void onDmMessageDeleteReceived(const QString& fromUserId, const QString& messageId);

private:
    /**
     * @brief Deletes this machine's copies of a stored DM message's images.
     * @param peerUserId The other participant.
     * @param messageId The message, by its timestamp.
     * @param release Also have the server drop what it still holds of them.
     */
    void forgetImagesOf(const QString& peerUserId, const QString& messageId, bool release);

    /**
     * @brief Whether a message in a conversation was written by the peer.
     *
     * An edit or a delete from the other side applies only to their own
     * messages; without this check they could rewrite ours.
     *
     * @param peerUserId The other participant.
     * @param messageId The message, by its timestamp.
     * @return true if the peer sent it.
     */
    bool peerAuthored(const QString& peerUserId, const QString& messageId) const;

    /** @brief The per-login session state. */
    session::ClientSession* session_;

    /** @brief Parses server frames and emits application events. */
    MessageController*      messageController_;

    /** @brief Manages page switching and the UI models. */
    UiController*           uiController_;

    /** @brief The connection to the server. */
    network::SocketManager* socketManager_;

    /** @brief How the user is asked questions. */
    ui::IUserPrompts*       prompts_;

    /**
     * @brief The display name for a user id.
     * @param userId The user to name.
     * @return Their username, or the id itself if the roster has no entry.
     */
    QString usernameForUserId(const QString& userId) const;

    /**
     * @brief The conversation-list preview for a message.
     * @param plaintext The message text, markup included.
     * @return One line, reply header removed and mentions named.
     */
    QString previewOf(const QString& plaintext) const;
};

} // namespace synapsys::controller