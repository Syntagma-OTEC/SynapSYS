#include "ChannelTypeController.h"

#include "src/controllers/sources/ChannelSources.h"
#include "src/session/ClientSession.h"
#include "src/ui/chat/ChannelBar.h"
#include "src/ui/pages/chat/ChatPage.h"

namespace synapsys::controller {

ChannelTypeController::ChannelTypeController(const ControllerContext& context, model::ChannelType type, const char* owner, QObject* parent)
    : QObject(parent), context_(context), type_(type), owner_(owner) {}

bool ChannelTypeController::isOpen() const {
    const quint64 channel = context_.session->currentChannelId();
    return context_.page && context_.session->currentDmPeerId().isEmpty() && channel != 0 && context_.session->threadParent(channel) == 0
        && context_.session->channelType(channel) == type_;
}

bool ChannelTypeController::may(ChannelAction action) const {
    return isOpen() && context_.sources->can(action);
}

void ChannelTypeController::watchPlace() {
    auto later = [this] { QMetaObject::invokeMethod(this, &ChannelTypeController::refreshPlace, Qt::QueuedConnection); };
    connect(context_.session, &session::ClientSession::currentChannelChanged, this, later);
    connect(context_.session, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(context_.session, &session::ClientSession::permissionsChanged, this, later);
}

void ChannelTypeController::refreshPlace() {
    if (!context_.page) return;
    if (isOpen()) {
        placeChanged();
        return;
    }
    context_.page->channelBar()->releaseButtons(owner_);
    placeLeft();
}

}
