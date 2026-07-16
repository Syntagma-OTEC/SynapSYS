#include "NetworkUtils.h"
#include "../utils/NCCrypt.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QStandardItem>
#include <QListView>
#include "../ui/components/UiMessageModel.h"
#include "../model/User.h"
#include "../model/Message.h"
#include "../controllers/MessageController.h"

using nerv::model::User;
using nerv::model::Message;
using nerv::controller::MessageController;

namespace NetworkUtils {

    void updateUserLists(QStandardItem* activeUsersItem, QStandardItem* offlineUsersItem, const QJsonObject& obj) {
        QJsonArray activeUsersJson = obj["activeUsers"].toArray();
        activeUsersItem->removeRows(0, activeUsersItem->rowCount());
        for (const QJsonValue& userVal : activeUsersJson) {
            User user = User::fromJson(QJsonDocument(userVal.toObject()).toJson());
            QString display = user.username();
            activeUsersItem->appendRow(new QStandardItem(display));
        }

        QJsonArray inactiveUsersJson = obj["inactiveUsers"].toArray();
        offlineUsersItem->removeRows(0, offlineUsersItem->rowCount());
        for (const QJsonValue& userVal : inactiveUsersJson) {
            User user = User::fromJson(QJsonDocument(userVal.toObject()).toJson());
            QString display = user.username();
            offlineUsersItem->appendRow(new QStandardItem(display));
        }
    }

    void processChatMessage(const QByteArray& jsonData, UiMessageModel* messageModel, QListView* listMessages, MessageController* controller) {
        Message msg = Message::fromJson(jsonData);
        if (msg.content().isEmpty() && !msg.deleted()) return;

        if (!msg.deleted()) {
            uint32_t key = controller ? controller->getChannelKey(msg.channelId()) : 0;
            NCCrypt crypt(key);
            msg.setContent(QString::fromStdString(crypt.msgDecrypt(msg.content().toStdString())));
        }

        messageModel->addMessage(msg);
        QModelIndex lastIndex = messageModel->index(messageModel->rowCount() - 1, 0);
        listMessages->scrollTo(lastIndex);
    }
}
