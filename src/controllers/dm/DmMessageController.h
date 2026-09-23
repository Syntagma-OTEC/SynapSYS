/**
 * @file DmMessageController.h
 * @brief Owns DM message content: send, receive, edit, delete.
 * @author SashexSRB
 *
 * Responsibility: encrypting/decrypting and relaying DM message content,
 * keeping local history (persistent, or the in-memory ephemeral cache on
 * ClientSession) in sync with what was sent/received, and pushing display
 * updates into the message list model when the affected peer is the one
 * currently on screen.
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
    explicit DmMessageController(
        session::ClientSession* session,
        MessageController*      messageController,
        UiController*           uiController,
        network::SocketManager* socketManager,
        ui::IUserPrompts*       prompts,
        QObject*                parent = nullptr
    );

    /** @brief Connects to MessageController's message-relevant signals. Call once. */
    void connectSignals();

public slots:
    void sendDmMessage(const QString& toUserId, const QString& plaintext);
    void sendDmMessageEdit(const QString& toUserId, const QString& messageId, const QString& newPlaintext);
    void sendDmMessageDelete(const QString& toUserId, const QString& messageId);

signals:
    /** @brief The conversation list's last-message preview for this peer should update. */
    void lastMessagePreviewChanged(const QString& peerUserId, const QString& preview, bool markUnread);

    /** @brief Something about the current peer's session may have changed; re-check the composer. */
    void composerRefreshNeeded(const QString& peerUserId);

private slots:
    void onDmMessageReceived(const QString& fromUserId, const crypto::DmRatchet::Header& header,
                                const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs);
    void onDmMessageRejected(const QString& toUserId, const QString& reason);
    void onDmMessageEditReceived(const QString& fromUserId, const QString& messageId,
                                const crypto::DmRatchet::Header& header,
                                const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs);
    void onDmMessageDeleteReceived(const QString& fromUserId, const QString& messageId);

private:
    session::ClientSession* session_;
    MessageController*      messageController_;
    UiController*           uiController_;
    network::SocketManager* socketManager_;
    ui::IUserPrompts*       prompts_;

    QString usernameForUserId(const QString& userId) const;
};

} // namespace synapsys::controller