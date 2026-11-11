/**
 * @file FavouriteChannels.cpp
 * @brief Implementation of FavouriteChannels.h.
 * @author SashexSRB
 */

#include "FavouriteChannels.h"
#include "LocalVault.h"

#include <sodium.h>

#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace synapsys::network {

namespace {
    bool isChannelId(const QString& id) {
        bool ok = false;
        return id.size() <= 20 && id.toULongLong(&ok) != 0 && ok && id == QString::number(id.toULongLong());
    }
}

FavouriteChannels& FavouriteChannels::instance() {
    static FavouriteChannels list;
    return list;
}

void FavouriteChannels::open(const QString& accountId, const QByteArray& masterKey) {
    close();
    if (masterKey.isEmpty() || pathFor(accountId).isEmpty()) return;

    accountId_ = accountId;
    masterKey_ = masterKey;

    const QString path = pathFor(accountId);
    if (QFile::exists(path)) {
        try {
            const QJsonObject envelope = LocalVault::readJson(path);
            QByteArray plain = envelope.contains("cipher") ? LocalVault::open(masterKey_, envelope) : QByteArray();
            const QJsonArray saved = QJsonDocument::fromJson(plain).object().value("channels").toArray();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

            // Only ids, each once, no more than the limit: a file changed by hand is read no further.
            for (const QJsonValue& v : saved) {
                const QString id = v.toString();
                if (ids_.size() >= kMaxEntries) break;
                if (isChannelId(id) && !ids_.contains(id)) ids_.append(id);
            }
        } catch (const std::exception& e) {
            qWarning() << "FavouriteChannels: could not open the saved list:" << e.what();
        }
    }

    emit changed();
}

void FavouriteChannels::close() {
    const bool had = !ids_.isEmpty();
    accountId_.clear();
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    ids_.clear();
    if (had) emit changed();
}

void FavouriteChannels::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

bool FavouriteChannels::add(const QString& channelId) {
    if (!isOpen() || !isChannelId(channelId) || ids_.contains(channelId) || ids_.size() >= kMaxEntries) return false;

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

void FavouriteChannels::save() const {
    if (!isOpen()) return;

    // Losing a save costs the list's order, not a message, so it is not fatal.
    try {
        QByteArray plain = QJsonDocument(QJsonObject{ {"channels", QJsonArray::fromStringList(ids_)} }).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey_, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(accountId_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "FavouriteChannels: could not save the list:" << e.what();
    }
}

QString FavouriteChannels::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("favourite_channels_"), accountId);
}

}
