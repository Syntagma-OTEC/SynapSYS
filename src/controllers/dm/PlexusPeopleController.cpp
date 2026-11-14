/**
 * @file PlexusPeopleController.cpp
 * @brief Implementation of PlexusPeopleController.h.
 * @author SashexSRB
 */

#include "PlexusPeopleController.h"

#include "src/controllers/MessageController.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/ui/components/models/DmConversationsModel.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>

#include <algorithm>
#include <iterator>

namespace synapsys::controller {

PlexusPeopleController::PlexusPeopleController(network::SocketManager* socket, MessageController* messages,
                                               DmConversationsModel* conversations, QObject* parent)
    : QObject(parent), socket_(socket), messages_(messages), conversations_(conversations) {
    soon_ = new QTimer(this);
    soon_->setSingleShot(true);
    soon_->setInterval(400);
    connect(soon_, &QTimer::timeout, this, &PlexusPeopleController::askAll);
    again_ = new QTimer(this);
    again_->setSingleShot(true);
    connect(again_, &QTimer::timeout, this, &PlexusPeopleController::askAll);
}

bool PlexusPeopleController::hasRow(const QString& peer) const {
    if (!conversations_) return false;
    for (int row = 0; row < conversations_->rowCount(); ++row)
        if (conversations_->index(row, 0).data(DmConversationsModel::PeerUserIdRole).toString() == peer) return true;
    return false;
}

bool PlexusPeopleController::wants(const QString& peer, bool pushed) const {
    if (!network::peer::isRemote(peer) || network::peer::isUnanswered(peer)) return false;
    if (hasRow(peer)) return true;
    return !pushed && asked_.contains(peer);
}

void PlexusPeopleController::onRefused(const QString& tag, const QString& error) {
    if (error != QLatin1String("RATE_LIMITED") && error != QLatin1String("NOT_LINKED")) return;

    // Those of that server not asked any more, and asked again after a wait that doubles each time, within bounds.
    for (auto it = asked_.begin(); it != asked_.end();)
        it = network::peer::tagOf(it.key()) == tag ? asked_.erase(it) : std::next(it);
    const int n = std::min(refusals_.value(tag) + 1, 8);
    refusals_.insert(tag, n);
    const qint64 wait = std::min<qint64>(qint64(kFirstBackoffMs) << (n - 1), kMaxBackoffMs);
    if (!again_->isActive() || again_->remainingTime() > wait) again_->start(static_cast<int>(wait));
}

void PlexusPeopleController::connectSignals() {
    // After every PEERS answer (each connection asks for it once the device is known): whoever was not asked yet.
    if (messages_) {
        connect(messages_, &MessageController::plexusPeersAnswered, this, &PlexusPeopleController::askAll);
        connect(messages_, &MessageController::plexusProfilesRefused, this, &PlexusPeopleController::onRefused);

        // An answer that came: that server's backoff starts over.
        connect(messages_, &MessageController::plexusProfilesTaken, this, [this](const QStringList& peers) {
            for (const QString& peer : peers) refusals_.remove(network::peer::tagOf(peer));
        });
        // Held by the message controller, which may outlive this one at quit: asked through a guard.
        messages_->setPlexusProfileFilter([self = QPointer<PlexusPeopleController>(this)](const QString& peer, bool pushed) {
            return self && self->wants(peer, pushed);
        });
    }

    // A conversation or a held request that appears: asked about a moment later, together with any others.
    // A row whose state changes (a held request accepted: its profile is kept from then on) is asked about again.
    if (conversations_) {
        connect(conversations_, &QAbstractItemModel::rowsInserted, soon_, qOverload<>(&QTimer::start));
        connect(conversations_, &QAbstractItemModel::dataChanged, soon_, qOverload<>(&QTimer::start));
    }

    // A new connection asks again: what changed meanwhile came as PROFILE_CHANGED only to connections that were up.
    if (socket_)
        connect(socket_, &network::SocketManager::connectionEnded, this, [this] {
            soon_->stop();
            again_->stop();
            asked_.clear();
            refusals_.clear();
        });
}

void PlexusPeopleController::askAll() {
    if (!conversations_) return;

    QStringList peers;
    QHash<QString, int> states;
    for (int row = 0; row < conversations_->rowCount(); ++row) {
        const QModelIndex index = conversations_->index(row, 0);
        const QString peer = index.data(DmConversationsModel::PeerUserIdRole).toString();
        const int state = index.data(DmConversationsModel::SessionStateRole).toInt();
        if (!network::peer::isRemote(peer) || network::peer::isUnanswered(peer) || asked_.value(peer, -1) == state) continue;
        peers << peer;
        states.insert(peer, state);
    }
    ask(peers, states);
}

void PlexusPeopleController::ask(const QStringList& peers, const QHash<QString, int>& states) {
    if (!socket_ || peers.isEmpty() || !network::PlexusPeersStore::instance().fetched()) return;

    for (const auto& [tag, userIds] : plexuspeople::profileBatches(peers)) {
        // Only a server linked now and carrying DMs answers; the others are asked once they are.
        const auto server = network::PlexusPeersStore::instance().byTag(tag);
        if (!server || !server->linked || !server->dm) continue;

        QJsonObject body{ { "server", server->fingerprint }, { "userIds", QJsonArray::fromStringList(userIds) } };
        if (!socket_->sendPlexusDmFrame(MAGIC_PLEXUS_PROFILES_FETCH, body)) return;
        for (const QString& userId : userIds) {
            const QString key = network::peer::remoteKey(tag, userId);
            asked_.insert(key, states.value(key, -1));
        }
    }
}

}
