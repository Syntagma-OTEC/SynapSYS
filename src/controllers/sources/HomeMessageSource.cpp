/**
 * @file HomeMessageSource.cpp
 * @brief A channel of this server's messages, through today's controllers.
 * @author SashexSRB
 */
#include "HomeMessageSource.h"

#include "src/controllers/chat/ChannelController.h"
#include "src/network/ComposerAttachments.h"
#include "src/model/Message.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/shared/SecureProtocol.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>

namespace synapsys::controller {

HomeMessageSource::HomeMessageSource(session::ClientSession* session, network::SocketManager* socket, ChannelController* channels,
                                     QObject* parent)
    : MessageSource(parent), session_(session), socket_(socket), channels_(channels) {}

MessageSource::Outcome HomeMessageSource::send(const QString& channelId, const QString& content, const QList<ComposerAttachments*>& trays) {
    if (!channels_->canEncryptFor(channelId)) {
        return Outcome::failed(QCoreApplication::translate("AppController", "messageBox.channelKeyMissing.title"),
                               QCoreApplication::translate("AppController", "messageBox.channelKeyMissing.body"));
    }
    QStringList ids;
    for (const ComposerAttachments* tray : trays) ids += tray->attachmentIds();
    socket_->sendMessage(model::Message(session_->user().username(), content, channelId), ids);
    channels_->noteSent(channelId.toULongLong());
    for (ComposerAttachments* tray : trays) tray->commitSent(false, true);
    return {};
}

MessageSource::Outcome HomeMessageSource::react(const QString& messageId, const QString& key, bool on) {
    // Shown once the server says so, to everyone at once, this account too.
    if (socket_->isConnected())
        socket_->sendSecureRequest(Magic::ReactionSet, QJsonDocument(QJsonObject{ {"messageId", messageId}, {"key", key}, {"on", on} })
                                                           .toJson(QJsonDocument::Compact));
    return {};
}

MessageSource::Outcome HomeMessageSource::edit(const QString& messageId, const QString& channelId, const QString& content) {
    channels_->sendMessageEdit(messageId, channelId, content);
    return {};
}

MessageSource::Outcome HomeMessageSource::remove(const QString& messageId, const QString& channelId) {
    channels_->sendMessageDelete(messageId, channelId);
    return {};
}

void HomeMessageSource::loadOlder() {
    channels_->requestMoreMessages();
}

}
