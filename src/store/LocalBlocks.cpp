#include "LocalBlocks.h"

#include "BlockedUsers.h"
#include "src/model/PeerRef.h"
#include "src/vault/AccountFiles.h"

#include <QJsonArray>
#include <QJsonObject>

namespace synapsys::network {

LocalBlocks::LocalBlocks() : SealedAccountStore({ &LocalBlocks::pathFor, false }) {}

LocalBlocks& LocalBlocks::instance() {
    static LocalBlocks blocks;
    return blocks;
}

namespace {
    const bool kSealed = SealedStores::add([]() -> SealedAccountStore& { return LocalBlocks::instance(); });
}

QString LocalBlocks::pathFor(const QString& accountId) {
    return AccountFiles::accountFile(QStringLiteral("blocked_local_"), accountId);
}

void LocalBlocks::set(const QString& peerKey, bool blocked, qint64 atMs) {
    if (blocked) blocks_.insert(peerKey, atMs);
    else blocks_.remove(peerKey);
    save();
}

void LocalBlocks::readPlain(const QJsonDocument& file) {
    // Only unanswered addresses, no more than the list holds: a file changed by hand is read no further.
    for (const QJsonValue& v : file.object().value("blocks").toArray()) {
        if (blocks_.size() >= BlockedUsers::kMaxEntries) break;
        const QJsonObject o = v.toObject();
        const QString id = o.value("id").toString();
        if (peer::isUnanswered(id)) blocks_.insert(id, qMax<qint64>(0, o.value("at").toString().toLongLong()));
    }
    BlockedUsers::instance().takeLocal(blocks_);
}

QJsonDocument LocalBlocks::writePlain() const {
    QJsonArray blocks;
    for (auto it = blocks_.constBegin(); it != blocks_.constEnd(); ++it)
        blocks.append(QJsonObject{ { "id", it.key() }, { "at", QString::number(it.value()) } });
    return QJsonDocument(QJsonObject{ { "blocks", blocks } });
}

void LocalBlocks::clearState() {
    blocks_.clear();
}

}
