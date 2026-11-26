#include "ControllerContext.h"

#include "src/network/SocketManager.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace synapsys::controller {

void ControllerContext::send(quint32 magic, const QJsonObject& request) const {
    if (!socket->isConnected()) return;
    socket->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
