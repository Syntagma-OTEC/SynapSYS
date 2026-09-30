#include "DmMessageController.h"

#include <QGuiApplication>
#include <QDateTime>
#include <QDebug>
#include <QStandardItem>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/DmSessionStore.h"
#include "src/network/DmHistoryStore.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/utils/DmMessageCrypto.h"
#include "src/model/Message.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/MessageMarkup.h"

using synapsys::model::Message;
using synapsys::network::DmSessionStore;
using synapsys::network::DmHistoryStore;
using synapsys::crypto::DmMessageCrypto;

namespace synapsys::controller {

DmMessageController::DmMessageController(
    session::ClientSession* session,
    MessageController*      messageController,
    UiController*           uiController,
    network::SocketManager* socketManager,
    ui::IUserPrompts*       prompts,
    QObject*                parent
)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      uiController_(uiController),
      socketManager_(socketManager),
      prompts_(prompts)
{
    Q_ASSERT(session_);
    Q_ASSERT(messageController_);
    Q_ASSERT(uiController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(prompts_);
}

void DmMessageController::connectSignals() {
    connect(messageController_, &MessageController::dmMessageReceived,
        this, &DmMessageController::onDmMessageReceived);
    connect(messageController_, &MessageController::dmMessageRejected,
        this, &DmMessageController::onDmMessageRejected);
    connect(messageController_, &MessageController::dmMessageEditReceived,
        this, &DmMessageController::onDmMessageEditReceived);
    connect(messageController_, &MessageController::dmMessageDeleteReceived,
        this, &DmMessageController::onDmMessageDeleteReceived);
}

QString DmMessageController::usernameForUserId(const QString& userId) const {
    auto* model = uiController_->getUsersTreeModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* userItem = category->child(row);
            if (userItem->data(UsersTreeModel::UserIdRole).toString() == userId)
                return userItem->data(UsersTreeModel::UsernameRole).toString();
        }
    }
    return userId;
}

QString DmMessageController::previewOf(const QString& plaintext) const {
    return MessageDocument::plainExcerpt(plaintext, [this](quint64 id) {
        return uiController_->getMessageModel()->nameForUserId(id);
    }, 60, [this](quint64 id) { return uiController_->getMessageModel()->nameForChannelId(id); });
}

bool DmMessageController::isEphemeral(const QString& peerUserId) const {
    if (!DmSessionStore::exists(session_->dmAccountId(), peerUserId)) return false;
    try { return DmSessionStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).ephemeral; }
    catch (const std::exception&) { return false; }
}

void DmMessageController::forgetImagesOf(const QString& peerUserId, const QString& messageId, bool release) {
    try {
        for (const auto& record : DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey())) {
            if (QString::number(record.timestampMs) != messageId) continue;
            utils::AttachmentImages::instance().forget(utils::MessageMarkup::attachments(record.plaintext), release);
            return;
        }
    } catch (const std::exception& e) {
        qWarning() << "Could not read DM history to remove a message's images:" << e.what();
    }
}

bool DmMessageController::sendDmMessage(const QString& toUserId, const QString& plaintext) {
    if (toUserId.isEmpty() || plaintext.isEmpty() || session_->dmAccountId().isEmpty()) return false;
    utils::AttachmentImages::instance().setDmAccount(session_->dmAccountId());

    QString ownUserId = QString::number(session_->user().userId());

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), toUserId, session_->dmMasterKey());
        qint64 timestampMs = QDateTime::currentMSecsSinceEpoch();

        crypto::DmRatchet::Header header;
        QByteArray messageKey = crypto::DmRatchet::nextSendingKey(dmSession.ratchet, header);

        // Written back before the message goes out. A chain step taken in memory and
        // lost to a crash would be taken again, using one key for two messages.
        DmSessionStore::store(session_->dmAccountId(), toUserId, session_->dmMasterKey(),
                              dmSession.ratchet, dmSession.ephemeral);

        DmMessageCrypto::Encrypted enc = DmMessageCrypto::encrypt(
            messageKey, plaintext, ownUserId, toUserId, timestampMs, header
        );
        sodium_memzero(messageKey.data(), messageKey.size());

        socketManager_->sendDmMessage(toUserId, enc.ciphertext, enc.nonce, timestampMs, header);

        Message msg(session_->user().username(), plaintext, QDateTime::fromMSecsSinceEpoch(timestampMs));
        msg.setId(QString::number(timestampMs));
        msg.setUserId(session_->user().userId());

        if (dmSession.ephemeral) {
            session_->appendEphemeralMessage(toUserId, msg);
        } else {
            DmHistoryStore::appendMessage(session_->dmAccountId(), toUserId, session_->dmMasterKey(),
                { ownUserId, toUserId, plaintext, timestampMs });
        }

        emit lastMessagePreviewChanged(toUserId, previewOf(plaintext), false);

        if (toUserId == session_->currentDmPeerId()) {
            uiController_->getMessageModel()->addMessage(msg);
        }
        return true;
    } catch (const std::exception& e) {
        qWarning() << "Failed to send DM to" << toUserId << ":" << e.what();
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmMessageNotSent.body"));
        return false;
    }
}

void DmMessageController::onDmMessageReceived(
    const QString& fromUserId, const crypto::DmRatchet::Header& header,
    const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs)
{
    if (session_->dmAccountId().isEmpty()) return;

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), fromUserId, session_->dmMasterKey());

        QByteArray messageKey = crypto::DmRatchet::receivingKey(dmSession.ratchet, header);
        QString plaintext = DmMessageCrypto::decrypt(
            messageKey, ciphertext, nonce,
            fromUserId, QString::number(session_->user().userId()), timestampMs, header
        );
        sodium_memzero(messageKey.data(), messageKey.size());

        // Only now: receivingKey may have ratcheted and banked skipped keys, and none
        // of that should survive a message that turned out to be forged.
        crypto::DmRatchet::consumeSkipped(dmSession.ratchet, header);
        DmSessionStore::store(session_->dmAccountId(), fromUserId, session_->dmMasterKey(),
                              dmSession.ratchet, dmSession.ephemeral);

        QString displayName = usernameForUserId(fromUserId);
        Message msg(displayName, plaintext, QDateTime::fromMSecsSinceEpoch(timestampMs));
        msg.setId(QString::number(timestampMs));
        msg.setUserId(fromUserId.toULongLong());

        if (dmSession.ephemeral) {
            session_->appendEphemeralMessage(fromUserId, msg);
        } else {
            DmHistoryStore::appendMessage(session_->dmAccountId(), fromUserId, session_->dmMasterKey(),
                { fromUserId, QString::number(session_->user().userId()), plaintext, timestampMs });
        }

        // Collected now, whether or not anyone is looking: the server keeps a
        // DM file only until its recipient has it.
        utils::AttachmentImages::instance().setDmAccount(session_->dmAccountId());
        for (const auto& image : utils::MessageMarkup::attachments(plaintext))
            utils::AttachmentImages::instance().collect(image, !dmSession.ephemeral);

        // Open and in front: a conversation left open behind another window
        // is not being read.
        const bool isActive = (fromUserId == session_->currentDmPeerId());
        const bool seen = isActive && QGuiApplication::applicationState() == Qt::ApplicationActive;
        emit lastMessagePreviewChanged(fromUserId, previewOf(plaintext), !seen);
        if (!seen) emit directMessageArrived(fromUserId, displayName);

        if (isActive) {
            uiController_->getMessageModel()->addMessage(msg);
        }
    } catch (const std::exception& e) {
        qWarning() << "Failed to decrypt DM from" << fromUserId << ":" << e.what();
    }
}

void DmMessageController::onDmMessageRejected(const QString& toUserId, const QString& reason) {
    qWarning() << "DM to" << toUserId << "rejected:" << reason;
    if (toUserId != session_->currentDmPeerId()) return;
    emit composerRefreshNeeded(toUserId);
}

void DmMessageController::sendDmMessageEdit(const QString& toUserId, const QString& messageId, const QString& newPlaintext) {
    if (toUserId.isEmpty() || messageId.isEmpty() || session_->dmAccountId().isEmpty()) return;
    QString ownUserId = QString::number(session_->user().userId());

    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), toUserId, session_->dmMasterKey());
        qint64 editTimestampMs = QDateTime::currentMSecsSinceEpoch();

        // An edit is a message like any other as far as the ratchet is
        // concerned: its own chain step, its own key.
        crypto::DmRatchet::Header header;
        QByteArray messageKey = crypto::DmRatchet::nextSendingKey(dmSession.ratchet, header);

        DmSessionStore::store(session_->dmAccountId(), toUserId, session_->dmMasterKey(),
                              dmSession.ratchet, dmSession.ephemeral);

        DmMessageCrypto::Encrypted enc = DmMessageCrypto::encrypt(
            messageKey, newPlaintext, ownUserId, toUserId, editTimestampMs, header);
        sodium_memzero(messageKey.data(), messageKey.size());

        socketManager_->sendDmMessageEdit(toUserId, messageId, enc.ciphertext, enc.nonce, editTimestampMs, header);

        if (dmSession.ephemeral) {
            session_->updateEphemeralMessage(toUserId, messageId, [&](Message& m) {
                m.setContent(newPlaintext);
                m.setEdited(true);
                m.setEditedAt(QDateTime::currentDateTime());
            });
        } else {
            DmHistoryStore::editMessage(session_->dmAccountId(), toUserId, session_->dmMasterKey(), messageId.toLongLong(), newPlaintext);
        }

        if (toUserId == session_->currentDmPeerId())
            uiController_->getMessageModel()->editMessage(messageId, newPlaintext);
    } catch (const std::exception& e) {
        qWarning() << "Failed to send DM edit to" << toUserId << ":" << e.what();
        prompts_->warn(QCoreApplication::translate("DmMessageController", "messageBox.dmEditNotSent.title"),
            QCoreApplication::translate("DmMessageController", "messageBox.dmEditNotSent.body"));
    }
}

void DmMessageController::sendDmMessageDelete(const QString& toUserId, const QString& messageId) {
    if (toUserId.isEmpty() || messageId.isEmpty() || session_->dmAccountId().isEmpty()) return;

    socketManager_->sendDmMessageDelete(toUserId, messageId);

    bool ephemeral = false;
    if (DmSessionStore::exists(session_->dmAccountId(), toUserId)) {
        try { ephemeral = DmSessionStore::load(session_->dmAccountId(), toUserId, session_->dmMasterKey()).ephemeral; }
        catch (const std::exception&) {}
    }

    if (ephemeral) {
        session_->updateEphemeralMessage(toUserId, messageId, [](Message& m) {
            m.setDeleted(true);
            m.setContent(QString());
        });
    } else {
        // Taken back perhaps before it was collected: the server's copy goes too.
        forgetImagesOf(toUserId, messageId, true);
        DmHistoryStore::deleteMessageRecord(session_->dmAccountId(), toUserId, session_->dmMasterKey(), messageId.toLongLong());
    }

    if (toUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->deleteMessage(messageId, false);
}

bool DmMessageController::peerAuthored(const QString& peerUserId, const QString& messageId) const {
    if (isEphemeral(peerUserId)) {
        for (const Message& m : session_->ephemeralMessages(peerUserId))
            if (m.id() == messageId) return m.userId() == peerUserId.toULongLong();
        return false;
    }
    try {
        for (const auto& record : DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey()))
            if (QString::number(record.timestampMs) == messageId) return record.fromUserId == peerUserId;
    } catch (const std::exception& e) {
        qWarning() << "Could not read DM history to check a message's author:" << e.what();
    }
    return false;
}

void DmMessageController::onDmMessageEditReceived(const QString& fromUserId, const QString& messageId,
                                                   const crypto::DmRatchet::Header& header,
                                                   const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs) {
    if (session_->dmAccountId().isEmpty()) return;
    // Theirs to change, not ours: the other side of a conversation cannot
    // rewrite what this side said.
    if (!peerAuthored(fromUserId, messageId)) {
        qWarning() << "Ignoring a DM edit from" << fromUserId << "of a message it did not write";
        return;
    }
    try {
        DmSessionStore::Session dmSession = DmSessionStore::load(session_->dmAccountId(), fromUserId, session_->dmMasterKey());

        QByteArray messageKey = crypto::DmRatchet::receivingKey(dmSession.ratchet, header);
        QString plaintext = DmMessageCrypto::decrypt(messageKey, ciphertext, nonce,
            fromUserId, QString::number(session_->user().userId()), timestampMs, header);
        sodium_memzero(messageKey.data(), messageKey.size());

        crypto::DmRatchet::consumeSkipped(dmSession.ratchet, header);
        DmSessionStore::store(session_->dmAccountId(), fromUserId, session_->dmMasterKey(),
                              dmSession.ratchet, dmSession.ephemeral);

        if (dmSession.ephemeral) {
            session_->updateEphemeralMessage(fromUserId, messageId, [&](Message& m) {
                m.setContent(plaintext);
                m.setEdited(true);
                m.setEditedAt(QDateTime::currentDateTime());
            });
        } else {
            DmHistoryStore::editMessage(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), messageId.toLongLong(), plaintext);
        }

        if (fromUserId == session_->currentDmPeerId())
            uiController_->getMessageModel()->editMessage(messageId, plaintext);
    } catch (const std::exception& e) {
        qWarning() << "Failed to decrypt DM edit from" << fromUserId << ":" << e.what();
    }
}

void DmMessageController::onDmMessageDeleteReceived(const QString& fromUserId, const QString& messageId) {
    if (session_->dmAccountId().isEmpty()) return;
    if (!peerAuthored(fromUserId, messageId)) {
        qWarning() << "Ignoring a DM delete from" << fromUserId << "of a message it did not write";
        return;
    }

    bool ephemeral = false;
    if (DmSessionStore::exists(session_->dmAccountId(), fromUserId)) {
        try { ephemeral = DmSessionStore::load(session_->dmAccountId(), fromUserId, session_->dmMasterKey()).ephemeral; }
        catch (const std::exception&) {}
    }

    if (ephemeral) {
        session_->updateEphemeralMessage(fromUserId, messageId, [](Message& m) {
            m.setDeleted(true);
            m.setContent(QString());
        });
    } else {
        forgetImagesOf(fromUserId, messageId, false);
        DmHistoryStore::deleteMessageRecord(session_->dmAccountId(), fromUserId, session_->dmMasterKey(), messageId.toLongLong());
    }

    if (fromUserId == session_->currentDmPeerId())
        uiController_->getMessageModel()->deleteMessage(messageId, false);
}

} // namespace synapsys::controller