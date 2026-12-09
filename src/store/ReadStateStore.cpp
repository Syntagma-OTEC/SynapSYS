#include "ReadStateStore.h"
#include "SealedAccountStore.h"

#include "src/model/Ids.h"
#include "src/platform/DevicePrivateFile.h"
#include "src/vault/AccountFiles.h"

#include <QDebug>
#include <QJsonObject>

namespace synapsys::network {

QString ReadStateStore::pathFor(const QString& accountId) {
    return AccountFiles::accountFile(QStringLiteral("read_state_"), accountId);
}

namespace {
    const bool kLinked = SealedStores::addFile({ &ReadStateStore::pathFor, true });
    constexpr int kVersion = 1;
}

ReadStateStore::ReadStateStore(const QString& accountId)
    : path_(pathFor(accountId))
{
    const QJsonObject file = synapsys::utils::DevicePrivateFile::read(path_).object();
    if (file.contains("version") && file.value("version").toInt() != kVersion) synapsys::utils::DevicePrivateFile::hold(path_);
    const QJsonObject channels = file.value("channels").toObject();
    for (auto it = channels.constBegin(); it != channels.constEnd() && positions_.size() < kMaxChannels; ++it) {
        const QString id = it.value().toString();
        if (model::ids::isDecimalId(it.key()) && model::ids::isDecimalId(id)) positions_.insert(it.key(), id);
    }
}

QString ReadStateStore::lastRead(const QString& channelId) const {
    return positions_.value(channelId);
}

bool ReadStateStore::setLastRead(const QString& channelId, const QString& messageId) {
    bool ok = false;
    const quint64 next = messageId.toULongLong(&ok);
    if (!model::ids::isDecimalId(channelId) || !model::ids::isDecimalId(messageId) || !ok || next == 0) return false;

    // Bounded: a new channel past the limit is not remembered, an old one moves on.
    if (!positions_.contains(channelId) && positions_.size() >= kMaxChannels) return false;

    // Snowflakes grow with time, so the larger id is the later message.
    const QString current = positions_.value(channelId);
    if (!current.isEmpty() && current.toULongLong() >= next) return false;

    positions_.insert(channelId, messageId);
    return true;
}

bool ReadStateStore::unreadFrom(const QString& channelId, const QString& messageId) {
    bool ok = false;
    const quint64 first = messageId.toULongLong(&ok);
    if (!model::ids::isDecimalId(channelId) || !model::ids::isDecimalId(messageId) || !ok || first <= 1) return false;

    // Never read here: there is no position to move back, nor room past the limit.
    const auto current = positions_.find(channelId);
    if (current == positions_.end()) return false;

    // The message before it in time has a smaller id; any smaller id will do.
    const quint64 before = first - 1;
    if (current->toULongLong() <= before) return false;

    *current = QString::number(before);
    return true;
}

void ReadStateStore::save() const {
    QJsonObject channels;
    for (auto it = positions_.constBegin(); it != positions_.constEnd(); ++it)
        channels.insert(it.key(), it.value());

    QJsonObject root;
    root["version"]  = kVersion;
    root["channels"] = channels;

    // Losing a save costs a badge that comes back, not data, so it is not fatal.
    if (!synapsys::utils::DevicePrivateFile::write(path_, QJsonDocument(root)))
        qWarning() << "ReadStateStore: could not save read positions";
}

}
