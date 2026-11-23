#include "HomeThreadSource.h"

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/sources/ChannelSource.h"
#include "src/model/ChannelType.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/shared/SecureProtocol.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

HomeThreadSource::HomeThreadSource(const ControllerContext& wiring, const ChannelSource* owner, quint64 channelId, QObject* parent)
    : ThreadSource(parent), w_(wiring), owner_(owner), channelId_(channelId) {
    // Connected after ThreadController's: a thread it did not keep (hidden, or under no channel seen) is left out.
    connect(w_.messages, &MessageController::threadsListed, this,
            [this](const QString& channelId, int offset, const QVector<model::Thread>& threads, bool more) {
        if (!open_ || offset < 0 || channelId.toULongLong() != channelId_ || (offset > 0 && !pageAsked_)) return;
        pageAsked_ = false;

        Page page{ {}, more, false };
        const quint64 me = static_cast<quint64>(w_.session->user().userId());
        for (const model::Thread& t : threads) {
            if (t.channelId != channelId_ || t.hidden || w_.session->threadParent(t.id) != channelId_) continue;
            page.threads.append({ QString::number(t.id), t.name, t.messageCount, t.lastActivity, t.followers.contains(me), t.locked,
                                  t.archived, t.isPrivate });
        }
        page.mayStart = owner_->can(ChannelAction::Post) && model::takesChat(w_.session->channelType(channelId_));
        if (offset == 0) emit firstPage(page);
        else emit nextPage(page);
    });

    // Asked too often for the moment: the page waited for is asked for again once it may.
    connect(w_.messages, &MessageController::requestRefusedForNow, this,
            [this](quint32 responseMagic, const QString& channelId, int retryAfterSeconds) {
        if (responseMagic != MAGIC_THREAD_LIST_RESPONSE || channelId.toULongLong() != channelId_) return;
        QTimer::singleShot(std::clamp(retryAfterSeconds, 1, 60) * 1000, this, [this] { if (open_) ask(offset_); });
    });
}

void HomeThreadSource::open() {
    open_ = true;
    pageAsked_ = false;
    ask(0);
}

void HomeThreadSource::loadMore(int shown) {
    if (!open_ || pageAsked_) return;
    pageAsked_ = true;
    ask(shown);
}

void HomeThreadSource::ask(int offset) {
    offset_ = offset;
    if (!w_.socket->isConnected()) return;
    const QJsonObject request{ {"channelId", QString::number(channelId_)}, {"offset", offset} };
    w_.socket->sendSecureRequest(MAGIC_THREAD_LIST, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
