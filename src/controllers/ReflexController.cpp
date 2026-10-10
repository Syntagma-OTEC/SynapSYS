#include "ReflexController.h"

#include "src/controllers/MessageController.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"

#include <QJsonDocument>

namespace synapsys::controller {

ReflexController::ReflexController(MessageController* messageController, synapsys::network::SocketManager* socketManager,
                                   synapsys::session::ClientSession* session, QObject* parent)
    : QObject(parent), messageController_(messageController), socketManager_(socketManager), session_(session) {
    Q_ASSERT(messageController_ && socketManager_ && session_);
    connect(messageController_, &MessageController::reflexFrame, this, &ReflexController::handleFrame);
}

void ReflexController::requestList() {
    send(MAGIC_REFLEX_LIST, QJsonObject());
}

void ReflexController::requestReflex(const QString& id) {
    send(MAGIC_REFLEX_GET, QJsonObject{ {"id", id} });
}

void ReflexController::save(const QString& id, const QJsonObject& definition, bool enabled, const QString& picture) {
    QJsonObject body{ {"definition", definition}, {"enabled", enabled} };
    if (!id.isEmpty()) body["id"] = id;
    if (!picture.isNull()) body["picture"] = picture;
    send(MAGIC_REFLEX_SAVE, body);
}

void ReflexController::remove(const QString& id) {
    send(MAGIC_REFLEX_DELETE, QJsonObject{ {"id", id} });
}

void ReflexController::setEnabled(const QString& id, bool enabled) {
    send(MAGIC_REFLEX_ENABLE, QJsonObject{ {"id", id}, {"enabled", enabled} });
}

void ReflexController::setPausedAll(bool paused) {
    send(MAGIC_REFLEX_PAUSE_ALL, QJsonObject{ {"paused", paused} });
}

void ReflexController::handleFrame(quint32 magic, const QJsonObject& obj) {
    const bool ok = obj.value("status").toString() == QLatin1String("success");
    switch (magic) {
        case MAGIC_REFLEX_LIST_RESPONSE:
            if (!ok) {
                emit actionFailed(obj.value("error").toString());
                break;
            }
            [[fallthrough]];
        case MAGIC_REFLEX_CHANGED:
            emit listReceived(obj.value("reflexes").toArray(), obj.value("pausedAll").toBool(), obj.value("limit").toInt(50));
            break;

        case MAGIC_REFLEX_GET_RESPONSE:
            if (ok) emit reflexReceived(obj.value("id").toString(), obj.value("definition").toObject(), obj.value("summary").toObject());
            else emit reflexFailed(obj.value("id").toString(), obj.value("error").toString());
            break;

        case MAGIC_REFLEX_SAVE_RESPONSE:
            if (ok) emit saved(obj.value("id").toString());
            else emit saveFailed(obj.value("error").toString(), obj);
            break;

        case MAGIC_REFLEX_DELETE_RESPONSE:
            if (ok) emit removed(obj.value("id").toString());
            else emit actionFailed(obj.value("error").toString());
            break;

        case MAGIC_REFLEX_ENABLE_RESPONSE:
        case MAGIC_REFLEX_PAUSE_ALL_RESPONSE:
            if (!ok) emit actionFailed(obj.value("error").toString());
            break;

        case MAGIC_REFLEX_NOTICE:
            emit pausedItself(obj.value("id").toString(), obj.value("name").toString(), obj.value("reason").toString(),
                              obj.value("args").toObject());
            break;

        default:
            break;
    }
}

void ReflexController::send(quint32 magic, const QJsonObject& request) {
    if (!socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
