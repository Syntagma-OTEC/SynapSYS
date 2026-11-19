/**
 * @file HomeMessageSource.cpp
 * @brief A channel of this server's messages, through today's controllers.
 * @author SashexSRB
 */
#include "HomeMessageSource.h"

#include "src/controllers/ChannelController.h"
#include "src/model/Message.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"

namespace synapsys::controller {

HomeMessageSource::HomeMessageSource(session::ClientSession* session, network::SocketManager* socket, ChannelController* channels,
                                     QObject* parent)
    : MessageSource(parent), session_(session), socket_(socket), channels_(channels) {}

MessageSource::SendResult HomeMessageSource::send(const QString& channelId, const QString& content, const QStringList& attachmentIds) {
    if (!channels_->canEncryptFor(channelId)) return SendResult::NoKey;
    socket_->sendMessage(model::Message(session_->user().username(), content, channelId), attachmentIds);
    channels_->noteSent(channelId.toULongLong());
    return SendResult::Sent;
}

void HomeMessageSource::edit(const QString& messageId, const QString& channelId, const QString& content) {
    channels_->sendMessageEdit(messageId, channelId, content);
}

void HomeMessageSource::remove(const QString& messageId, const QString& channelId) {
    channels_->sendMessageDelete(messageId, channelId);
}

void HomeMessageSource::loadOlder() {
    channels_->requestMoreMessages();
}

}
