/**
 * @file FavouriteChannels.cpp
 * @brief Implementation of FavouriteChannels.h.
 * @author SashexSRB
 */

#include "FavouriteChannels.h"

#include "src/model/Ids.h"
#include "src/vault/AccountFiles.h"

#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace synapsys::network {

FavouriteChannels::FavouriteChannels() : SealedAccountStore({ &FavouriteChannels::pathFor, true }) {}

FavouriteChannels& FavouriteChannels::instance() {
    static FavouriteChannels list;
    return list;
}

namespace {
    const bool kSealed = SealedStores::add([]() -> SealedAccountStore& { return FavouriteChannels::instance(); });
}

void FavouriteChannels::readPlain(const QJsonDocument& file) {
    const QJsonArray saved = file.object().value("channels").toArray();

    // Only ids, each once, no more than the limit: a file changed by hand is read no further.
    for (const QJsonValue& v : saved) {
        const QString id = v.toString();
        if (ids_.size() >= kMaxEntries) break;
        if (model::ids::isDecimalId(id) && !ids_.contains(id)) ids_.append(id);
    }

    emit changed();
}

void FavouriteChannels::clearState() {
    const bool had = !ids_.isEmpty();
    ids_.clear();
    if (had) emit changed();
}

bool FavouriteChannels::add(const QString& channelId) {
    if (!isOpen() || !model::ids::isDecimalId(channelId) || ids_.contains(channelId) || ids_.size() >= kMaxEntries) return false;

    ids_.append(channelId);
    save();
    emit changed();
    return true;
}

void FavouriteChannels::remove(const QString& channelId) {
    if (ids_.removeAll(channelId) == 0) return;

    save();
    emit changed();
}

void FavouriteChannels::reorder(const QStringList& order) {
    // The same ids and nothing else, or it is not a reordering.
    if (order.size() != ids_.size() || QSet<QString>(order.cbegin(), order.cend()) != QSet<QString>(ids_.cbegin(), ids_.cend()))
        return;
    if (order == ids_) return;

    ids_ = order;
    save();
    emit changed();
}

QJsonDocument FavouriteChannels::writePlain() const {

    return QJsonDocument(QJsonObject{ {"channels", QJsonArray::fromStringList(ids_)} });
}

QString FavouriteChannels::pathFor(const QString& accountId) {
    return AccountFiles::accountFile(QStringLiteral("favourite_channels_"), accountId);
}

}
