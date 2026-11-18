/**
 * @file HubStore.cpp
 * @brief Implementation of HubStore.h.
 * @author SashexSRB
 */

#include "HubStore.h"

#include "src/network/LocalVault.h"

#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

#include <sodium.h>

namespace synapsys::controller::hub {

QString HubStore::pathFor(const QString& accountId) {
    return network::LocalVault::accountFile(QStringLiteral("hub_"), accountId);
}

HubStore::Contents HubStore::load(const QString& accountId, const QByteArray& masterKey) {
    Contents out;
    const QString path = pathFor(accountId);
    if (path.isEmpty() || masterKey.isEmpty() || !QFile::exists(path)) return out;

    try {
        QByteArray plain = network::LocalVault::open(masterKey, network::LocalVault::readJson(path));
        const QJsonObject root = QJsonDocument::fromJson(plain).object();
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        out.reads = hubwire::readsFromJson(root.value(QLatin1String("reads")).toObject());
        out.waiting = hubwire::waitingFromJson(root.value(QLatin1String("waiting")).toArray());
        for (const QJsonValue& v : root.value(QLatin1String("unsend")).toArray()) {
            if (out.unsend.size() >= hubwire::kWaitingMax) break;
            const QJsonObject o = v.toObject();
            hubwire::WaitingOp op;
            op.hostFp = o.value(QLatin1String("hostFp")).toString();
            op.hub = o.value(QLatin1String("hub")).toString();
            op.opId = o.value(QLatin1String("opId")).toString();
            if (hubwire::isHostFp(op.hostFp) && model::ids::isHexId(op.hub) && model::ids::isHexId(op.opId)) out.unsend.append(op);
        }
    } catch (const std::exception& e) {
        qWarning() << "Hubs: the kept hub file does not open:" << e.what();
    }
    return out;
}

bool HubStore::save(const QString& accountId, const QByteArray& masterKey, const Contents& contents) {
    const QString path = pathFor(accountId);
    if (path.isEmpty() || masterKey.isEmpty()) return false;

    // Nothing left to keep: no file either.
    if (contents.reads.isEmpty() && contents.waiting.isEmpty() && contents.unsend.isEmpty()) {
        if (QFile::exists(path)) network::LocalVault::removeFile(path);
        return true;
    }

    try {
        QJsonArray unsend;
        for (const hubwire::WaitingOp& op : contents.unsend)
            unsend.append(QJsonObject{ { "hostFp", op.hostFp }, { "hub", op.hub }, { "opId", op.opId } });
        QByteArray plain = QJsonDocument(QJsonObject{ { "reads", hubwire::readsToJson(contents.reads) },
                                                      { "waiting", hubwire::waitingToJson(contents.waiting) },
                                                      { "unsend", unsend } })
                               .toJson(QJsonDocument::Compact);
        QJsonObject sealed = network::LocalVault::seal(masterKey, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        sealed["v"] = 1;
        network::LocalVault::writeJsonAtomically(path, sealed);
        return true;
    } catch (const std::exception& e) {
        qWarning() << "Hubs: could not keep the hub file:" << e.what();
        return false;
    }
}

}
