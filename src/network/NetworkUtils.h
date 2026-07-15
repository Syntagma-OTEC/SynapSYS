/**
* @file NetworkUtils.h
 * @brief Utilities for processing network-related chat data and user lists.
 * @author SashexSRB
 */
#pragma once

#include <QByteArray>
#include <QJsonObject>

class QStandardItem;
class QListView;
class UiMessageModel;

namespace nerv::controller { class MessageController; }

namespace NetworkUtils {
    void updateUserLists(
        QStandardItem* activeUsersItem,
        QStandardItem* offlineUsersItem,
        const QJsonObject& obj
    );

    void processChatMessage(
        const QByteArray& jsonData,
        UiMessageModel* messageModel,
        QListView* listMessages,
        nerv::controller::MessageController* msgController
    );
}