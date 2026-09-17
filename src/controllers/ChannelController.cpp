#include "ChannelController.h"

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/SecureProtocol.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/dialogs/ChannelManagerDialog.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/utils/NCCrypt.h"
#include "ui_mainwindow.h"

#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QScrollBar>
#include <QCoreApplication>
#include <QStandardItem>

namespace synapsys::controller {

ChannelController::ChannelController(
    Ui::MainWindow*          ui,
    UiController*            uiController,
    MessageController*       messageController,
    network::SocketManager*  socketManager,
    session::ClientSession*  session,
    QObject*                 parent
)
    : QObject(parent),
      ui_(ui),
      uiController_(uiController),
      messageController_(messageController),
      socketManager_(socketManager),
      session_(session)
{
    Q_ASSERT(ui_);
    Q_ASSERT(uiController_);
    Q_ASSERT(messageController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(session_);
}

void ChannelController::connectSignals() {
    connect(ui_->channelTree->selectionModel(),
            &QItemSelectionModel::currentChanged,
            this, &ChannelController::onChannelSelected);

    connect(ui_->listMessages->verticalScrollBar(), &QScrollBar::valueChanged,
        this, [this](int value) {
            if (value == ui_->listMessages->verticalScrollBar()->minimum()) {
                this->requestMoreMessages();
            }
        });

    connect(uiController_, &UiController::requestChannelUpdate,
            this, &ChannelController::handleChannelsUpdate);

    connect(uiController_, &UiController::bulkDeleteMessagesRequested,
        this, &ChannelController::handleBulkDeleteMessages);
    connect(uiController_, &UiController::bulkMoveMessagesRequested,
        this, &ChannelController::handleBulkMoveMessages);
    connect(messageController_, &MessageController::bulkMessagesChanged,
    this, [this](const QString& channelId) {
        if (!channelId.isEmpty() && channelId.toULongLong() == session_->currentChannelId()) {
            uiController_->getMessageModel()->clear();
            loadMessagesForChannel(session_->currentChannelId());
        }
    });
}

void ChannelController::onChannelSelected(
    const QModelIndex& current,
    const QModelIndex& previous)
{
    Q_UNUSED(previous)

    session_->setCurrentDmPeerId(QString());
    ui_->dmConversationsView->clearSelection();

    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setDmContext(false);

    if (!current.isValid() || !current.parent().isValid()) {
        resetToNoChannelState();
        return;
    }

    auto* item = uiController_->getChannelModel()->itemFromIndex(current);
    if (!item) { resetToNoChannelState(); return; }

    const QVariant idData = item->data(PersistentIdRole);
    if (!idData.isValid()) { resetToNoChannelState(); return; }

    QString idStr;
    if (idData.userType() == QMetaType::QString)
        idStr = idData.toString();
    else if (idData.canConvert<qlonglong>())
        idStr = QString::number(idData.toULongLong());

    if (idStr.isEmpty() || idStr.startsWith("temp-")) {
        resetToNoChannelState();
        return;
    }

    const uint64_t newId = idStr.toULongLong();
    if (newId == 0 || newId == session_->currentChannelId()) return;

    session_->setCurrentChannelId(newId);
    emit typingResetRequested();
    ui_->inputMessage->setEnabled(true);
    ui_->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInput.text")
    );
    messageController_->setCurrentChannelId(QString::number(session_->currentChannelId()));
    uiController_->getMessageModel()->clear();
    emit composerResetRequested();
    loadMessagesForChannel(newId);
}

void ChannelController::resetToNoChannelState() {
    emit composerResetRequested();
    emit typingResetRequested();
    session_->setCurrentChannelId(0);
    uiController_->getMessageModel()->clear();
    ui_->listMessages->viewport()->update();
    ui_->inputMessage->setEnabled(false);
    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setDmContext(false);
    ui_->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInputNoChannel.text")
    );
}

void ChannelController::handleChannelsUpdate(const QByteArray& payload) {
    if (payload.isEmpty()) {
        qDebug() << "[Channel] Empty payload — skipping send";
        return;
    }
    socketManager_->sendSecureRequest(MAGIC_CHANNEL_UPDATE, payload, LAYER_AEAD);
}

void ChannelController::loadMessagesForChannel(uint64_t channelId) {
    if (!socketManager_->isConnected()) return;

    QJsonObject req;
    req["channelId"] = QString::number(channelId);
    socketManager_->sendSecureRequest(
        MAGIC_CHANNEL_HISTORY,
        QJsonDocument(req).toJson(QJsonDocument::Compact),
        LAYER_AEAD
    );
}

void ChannelController::requestMoreMessages() {
    if (!socketManager_->isConnected() || session_->currentChannelId() == 0) return;

    QString oldest = uiController_->getMessageModel()->oldestMessageId();
    if (oldest.isEmpty()) return;

    QJsonObject req;
    req["channelId"] = QString::number(session_->currentChannelId());
    req["before"]    = oldest;
    req["limit"]     = 50;

    socketManager_->sendSecureRequest(
        MAGIC_CHANNEL_HISTORY,
        QJsonDocument(req).toJson(QJsonDocument::Compact)
    );
}

void ChannelController::sendMessageEdit(
    const QString& messageId,
    const QString& channelId,
    const QString& newContent)
{
    if (!socketManager_->isConnected()) return;

    // Re-encrypt with NCCrypt before sending
    uint32_t key = messageController_->getChannelKey(channelId);
    NCCrypt crypt(key);
    QString encrypted = QString::fromStdString(crypt.msgEncrypt(newContent.toStdString()));

    QJsonObject obj;
    obj["messageId"] = messageId;
    obj["channelId"] = channelId;
    obj["content"]   = encrypted;

    socketManager_->sendSecureRequest(
        MAGIC_MSG_EDIT,
        QJsonDocument(obj).toJson(QJsonDocument::Compact)
    );
}

void ChannelController::sendMessageDelete(
    const QString& messageId,
    const QString& channelId)
{
    if (!socketManager_->isConnected()) return;

    QJsonObject obj;
    obj["messageId"] = messageId;
    obj["channelId"] = channelId;

    socketManager_->sendSecureRequest(
        MAGIC_MSG_DELETE,
        QJsonDocument(obj).toJson(QJsonDocument::Compact)
    );
}

void ChannelController::handleBulkDeleteMessages(const QStringList& messageIds) {
    if (messageIds.isEmpty() || session_->currentChannelId() == 0) return;
    QJsonObject obj;
    obj["channelId"] = QString::number(session_->currentChannelId());
    QJsonArray idsArray;
    for (const auto& id : messageIds) idsArray.append(id);
    obj["messageIds"] = idsArray;
    socketManager_->sendSecureRequest(MAGIC_MSG_BULK_DELETE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void ChannelController::handleBulkMoveMessages(const QStringList& messageIds, const QString& targetChannelId) {
    if (messageIds.isEmpty() || targetChannelId.isEmpty() || session_->currentChannelId() == 0) return;

    uint32_t targetKey = messageController_->getChannelKey(targetChannelId);
    NCCrypt crypt(targetKey);

    auto* model = uiController_->getMessageModel();
    QJsonArray itemsArray;

    for (const auto& id : messageIds) {
        for (int row = 0; row < model->rowCount(); ++row) {
            QModelIndex idx = model->index(row);
            if (idx.data(UiMessageModel::MessageIdRole).toString() != id) continue;
            if (idx.data(UiMessageModel::DeletedRole).toBool()) break; // nothing to re-encrypt, skip

            QString plaintext = idx.data(UiMessageModel::ContentRole).toString();
            QString reEncrypted = QString::fromStdString(crypt.msgEncrypt(plaintext.toStdString()));

            QJsonObject item;
            item["messageId"] = id;
            item["content"]   = reEncrypted;
            itemsArray.append(item);
            break;
        }
    }

    if (itemsArray.isEmpty()) return;

    QJsonObject obj;
    obj["targetChannelId"] = targetChannelId;
    obj["items"] = itemsArray;
    socketManager_->sendSecureRequest(MAGIC_MSG_BULK_MOVE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void ChannelController::switchToFirstAvailableChannel() {
    auto* model = uiController_->getChannelModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* channelItem = category->child(row);
            QVariant idData = channelItem->data(PersistentIdRole);
            if (!idData.isValid()) continue;

            QString idStr = idData.userType() == QMetaType::QString
                ? idData.toString() : QString::number(idData.toULongLong());
            if (idStr.isEmpty() || idStr.startsWith("temp-") || idStr == "0") continue;

            QModelIndex idx = channelItem->index();
            ui_->channelTree->setCurrentIndex(idx);
            onChannelSelected(idx, QModelIndex());
            return;
        }
    }
    // No channels at all — DM view just stays cleared, nothing to switch to.
}

} // namespace synapsys::controller