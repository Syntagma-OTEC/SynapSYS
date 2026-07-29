#include "MessageController.h"

#include <QApplication>

#include "../utils/NCCrypt.h"
#include "../model/qt/UiMessageModel.h"
#include "qjsonarray.h"
#include <QJsonDocument>
#include <QListView>

using nerv::controller::MessageController;

MessageController::MessageController(UiMessageModel* messageModel, QListView* listMessages,
                               QStandardItem* activeUsers, QStandardItem* offlineUsers,
                               QObject* parent)
    : QObject(parent), messageModel(messageModel), listMessages(listMessages),
      activeUsersItem(activeUsers), offlineUsersItem(offlineUsers) {}

QString MessageController::getProfilePicture(const QString& username) const {
    return profilePictureCache.value(username, "");
}

void MessageController::updateProfilePictureCache(const User& user) {
    QString username = user.username();
    QString profilePic = user.profilePicture();
    if (!username.isEmpty() && !profilePic.isEmpty()) {
        profilePictureCache[username] = profilePic;
        messageModel->setProfilePictureCache(profilePictureCache);
    }
}

void MessageController::displayChatMessage(const Message& msg) {
    if (msg.content().isEmpty() && !msg.deleted()) return;

    Message displayMsg = msg;
    if (!displayMsg.deleted()) {
        uint32_t key = getChannelKey(displayMsg.channelId());
        NCCrypt crypt(key);
        displayMsg.setContent(QString::fromStdString(crypt.msgDecrypt(displayMsg.content().toStdString())));
    }

    messageModel->addMessage(displayMsg);
    QModelIndex lastIndex = messageModel->index(messageModel->rowCount() - 1, 0);
    listMessages->scrollTo(lastIndex);
}

QString MessageController::getErrorMessage(const QString& codeOrMsg) {
    if (codeOrMsg == "CREDENTIALS")
        return QApplication::translate("MessageController", "messageBox.invalidCredentials.error");
    if (codeOrMsg == "USER_NOT_FOUND")
        return QApplication::translate("MessageController", "messageBox.userNotFound.error");
    if (codeOrMsg == "MISSING_FIELDS")
        return QApplication::translate("MessageController", "messageBox.missingFields.error");
    if (codeOrMsg == "INVALID_JSON" || codeOrMsg == "INVALID_FORMAT")
        return QApplication::translate("MessageController", "messageBox.invalidJSON.error");
    if (codeOrMsg == "USER_EXISTS")
        return QApplication::translate("MessageController", "messageBox.userExists.error");
    if (codeOrMsg == "INVITE_EXPIRED")
        return QApplication::translate("MessageController", "messageBox.inviteExpired.error");
    if (codeOrMsg == "INVITE_ALREADY_USED")
        return QApplication::translate("MessageController", "messageBox.inviteAlreadyUsed.error");
    if (codeOrMsg == "INVITE_INVALID")
        return QApplication::translate("MessageController", "messageBox.inviteInvalid.error");
    if (codeOrMsg == "TOO_MANY_ATTEMPTS")
        return QApplication::translate("MessageController", "messageBox.tooManyAttempts.error");
    return codeOrMsg;
}

void MessageController::processMessage(const QByteArray& rawData, quint32 magic) {
    if (rawData.isEmpty()) {
        qDebug() << "Empty message received";
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(rawData);
    QJsonObject obj = doc.object();

    switch (magic) {
    case MAGIC_LOGIN_RESPONSE: {
        QString status = obj["status"].toString().toLower();
        if (status == "success") {
            if (obj.contains("user") && obj["user"].isObject()) {
                QJsonObject userObj = obj["user"].toObject();
                User user = User::fromJson(QJsonDocument(userObj).toJson(QJsonDocument::Compact));

                if (!user.username().isEmpty()) {
                    updateProfilePictureCache(user);
                    emit loginSuccessful(user);

                    if (obj.contains("channels") && obj["channels"].isArray()) {
                        QJsonArray channelsArray = obj["channels"].toArray();
                        emit channelsLoaded(channelsArray);

                        for (const auto& val : channelsArray) {
                            if (!val.isObject()) continue;
                            QJsonObject catObj = val.toObject();
                            if (!catObj.contains("channels") || !catObj["channels"].isArray()) continue;
                            for (const auto& chVal : catObj["channels"].toArray()) {
                                if (!chVal.isObject()) continue;
                                QJsonObject chObj = chVal.toObject();
                                QString chId = chObj["id"].toString();
                                QString keyStr = chObj["key"].toString();
                                if (!chId.isEmpty() && !keyStr.isEmpty()) {
                                    bool ok = false;
                                    uint32_t key = static_cast<uint32_t>(keyStr.toLongLong(&ok));
                                    if (ok) channelKeys[chId] = key;
                                }
                            }
                        }
                    } else {
                        qWarning() << "Login success but no channels array in payload";
                    }
                } else {
                    emit loginFailed("Invalid user data in response");
                }
            } else {
                emit loginFailed("Missing user object in success response");
            }
            return;
        } else {
            QString errorMsg = obj["error"].toString(obj["message"].toString("Login failed"));
            QString displayMsg = getErrorMessage(errorMsg);

            if (errorMsg == "TOO_MANY_ATTEMPTS" && obj.contains("retryAfterSeconds")) {
                int wait = obj["retryAfterSeconds"].toInt();
                displayMsg += QString(" (%1s)").arg(wait);
            }

            emit loginFailed(displayMsg);
        }
        break;
    }

    case MAGIC_REGISTER_RESPONSE: {
        QString status = obj["status"].toString().toLower();
        if (status == "success" || status == "register_ok") {
            if (obj.contains("user") && obj["user"].isObject()) {
                User user = User::fromJson(
                    QJsonDocument(obj["user"].toObject()).toJson(QJsonDocument::Compact)
                );
                if (!user.username().isEmpty()) {
                    QString accountId = obj["accountId"].toString();
                    QStringList backupCodes;
                    if (obj.contains("backupCodes") && obj["backupCodes"].isArray()) {
                        for (const auto& v : obj["backupCodes"].toArray())
                            backupCodes << v.toString();
                    }
                    emit registerSuccessful(user, accountId, backupCodes);
                }
            }
            return;
        }

        QString errorMsg = obj["error"].toString("Registration failed");
        QString displayMsg = getErrorMessage(errorMsg);

        if (errorMsg == "TOO_MANY_ATTEMPTS" && obj.contains("retryAfterSeconds")) {
            int wait = obj["retryAfterSeconds"].toInt();
            displayMsg += QString(" (%1s)").arg(wait);
        }

        emit registerFailed(displayMsg);

        break;
    }

    case MAGIC_UPDATE_RESPONSE: {
        QString status = obj["status"].toString().toLower();
        if (status == "success" || status == "update_ok") {
            if (obj.contains("user")) {
                User user = User::fromJson(
                            QJsonDocument(obj["user"].toObject()).toJson(QJsonDocument::Compact)
                            );
                if (!user.username().isEmpty()) {
                    updateProfilePictureCache(user);
                    emit updateSuccessful(user);
                }
            }
            return;
        } else {
            QString errorMsg = obj["error"].toString("Update failed");
            emit updateFailed(getErrorMessage(errorMsg));
            return;
        }
        break;
    }

    case MAGIC_BACKUP_RECOVERY_RESPONSE:
    case MAGIC_RECOVERY_RESPONSE: {
        QString status = obj["status"].toString().toLower();
        if (status == "success") {
            emit recoverySuccessful();
        } else {
            QString err = obj["error"].toString("Recovery failed");
            emit recoveryFailed(err);
        }
        break;
    }

    case MAGIC_CHAT_MESSAGE:
    case MAGIC_CHAT_HISTORY: {
        if (obj.contains("message") && obj["message"].isObject()) {
            QJsonObject msgObj = obj["message"].toObject();
            Message msg = Message::fromJson(QJsonDocument(msgObj).toJson(QJsonDocument::Compact));

            if (msg.channelId() == currentChannelId || msg.channelId().isEmpty()) {
                emit chatMessageReceived(msg);
            }
        } else {
            qWarning() << "Invalid chat message payload";
        }
        break;
    }

    case MAGIC_MSG_EDIT_BROADCAST: {
        QString messageId  = obj["messageId"].toString();
        QString newContent = obj["content"].toString();
        QString channelId  = obj["channelId"].toString();
        if (!messageId.isEmpty())
            emit messageEdited(messageId, newContent, channelId);
        break;
    }

    case MAGIC_MSG_DELETE_BROADCAST: {
        QString messageId = obj["messageId"].toString();
        QString channelId = obj["channelId"].toString();
        bool hard         = obj["hard"].toBool(false);
        if (!messageId.isEmpty())
            emit messageDeleted(messageId, channelId, hard);
        break;
    }

    case MAGIC_CHANNEL_HISTORY: {
        if (!obj.contains("channelId") || !obj.contains("messages") || !obj["messages"].isArray()) {
            qWarning() << "Invalid channel history response";
            break;
        }

        QString channelId  = obj["channelId"].toString();
        bool    hasMore    = obj["hasMore"].toBool(false);
        bool    isPagination = obj.contains("before"); // pagination request had "before"
        QJsonArray msgsArray = obj["messages"].toArray();

        QVector<Message> messages;
        messages.reserve(msgsArray.size());
        for (const auto& val : msgsArray) {
            if (!val.isObject()) continue;
            messages.append(Message::fromJson(
                QJsonDocument(val.toObject()).toJson(QJsonDocument::Compact)));
        }

        if (isPagination)
            emit olderMessagesReceived(channelId, messages, hasMore);
        else
            emit channelHistoryReceived(channelId, messages);
        break;
    }

    case MAGIC_USER_STATUS_UPDATE: {
        QString msg = obj["message"].toString();
        if (!msg.isEmpty()) {
            emit systemMessageReceived(msg);
        }
        break;
    }

    case MAGIC_USER_LIST_UPDATE: {
        emit userListUpdated(obj);

        auto cacheFromArray = [&](const QJsonArray& arr) {
            for (const auto& item : arr) {
                QJsonObject u = item.toObject();
                QString username = u["username"].toString();
                QString profilePic = u["profilePicture"].toString();
                if (!username.isEmpty() && !profilePic.isEmpty()) {
                    profilePictureCache[username] = profilePic;
                }
            }
        };

        cacheFromArray(obj["activeUsers"].toArray());
        cacheFromArray(obj["inactiveUsers"].toArray());
        messageModel->setProfilePictureCache(profilePictureCache);
        break;
    }

    case MAGIC_CHANNEL_RESPONSE: {
        if (!obj.contains("success")) {
            qWarning() << "Invalid channel response (missing success field)";
            break;
        }

        bool success = obj["success"].toBool();
        if (!success) {
            QString error = obj["error"].toString("Unknown server error");
            qWarning() << "Channel batch failed: " << error;
            emit systemMessageReceived("Channel update failed: " + error);
            break;
        }

        // extract mappings
        QHash<QString, uint64_t> mappings;
        if (obj.contains("mappings") && obj["mappings"].isObject()) {
            QJsonObject mapObj = obj["mappings"].toObject();
            for (auto it = mapObj.constBegin(); it != mapObj.constEnd(); ++it) {
                QString tempId = it.key();
                QString realStr = it.value().toString();
                bool ok;
                uint64_t realId = realStr.toULongLong(&ok);
                if (ok) {
                    mappings[tempId] = realId;
                } else {
                    qWarning() << "Invalid real ID in mapping: " << realStr;
                }
            }
        }

        qDebug() << "Channel batch successful. Mappings count:" << mappings.size();
        emit channelMappingsReceived(mappings);

        break;
    }

    case MAGIC_USER_MGMT_ACTION_RESPONSE: {
        QString status = obj["status"].toString().toLower();
        QString action  = obj["action"].toString();
        QString userId  = obj["userId"].toString();
        if (status == "success") {
            emit userManagementActionResult(true, action, userId, QString());
        } else {
            QString err = obj["error"].toString("Action failed");
            emit userManagementActionResult(false, action, userId, getErrorMessage(err));
        }
        break;
    }

    case MAGIC_TYPING_INDICATOR: {
        QString channelId = obj["channelId"].toString();
        QString username  = obj["username"].toString();
        bool isTyping     = obj["isTyping"].toBool();
        if (!channelId.isEmpty() && !username.isEmpty())
            emit typingStatusChanged(channelId, username, isTyping);
        break;
    }

    case MAGIC_SYSTEM_MESSAGE: {
        QString msg = obj["message"].toString();
        if (!msg.isEmpty()) {
            emit systemMessageReceived(msg);
            qDebug() << "System message received:" << msg;
        }
        break;
    }

    case MAGIC_LOGOUT: {
        QString reason = QString::fromUtf8(rawData);
        emit logoutReceived(reason.isEmpty() ? "Disconnected from server" : reason);
        break;
    }

    case MAGIC_ERROR_UNREACHABLE: {
        QString reason = QString::fromUtf8(rawData);
        emit serverUnreachable(reason);
        qDebug() << reason;
        break;
    }

    case MAGIC_ERROR: {
        QString code = obj["error"].toString();
        emit forcedDisconnectReceived(code);
        break;
    }

    default: {
        qWarning() << "Unhandled magic value:" << Qt::hex << magic << "payload:" << obj;
        // Optional: last-ditch attempt to salvage old messages
        if (obj.contains("message") && obj["message"].isObject()) {
            Message msg = Message::fromJson(QJsonDocument(obj["message"].toObject()).toJson(QJsonDocument::Compact));
            emit chatMessageReceived(msg);
            qDebug() << "Fallback: treated as chat message";
        } else if (obj.contains("activeUsers") || obj.contains("inactiveUsers")) {
            emit userListUpdated(obj);
            qDebug() << "Fallback: treated as user list update";
        } else {
            qDebug() << "Received unknown message from the server.";
            break;
        }
        break;
    }
    }
}
