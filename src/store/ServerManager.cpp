#include "ServerManager.h"
#include "src/platform/AppPaths.h"
#include "src/content/TextSanitize.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>
#include <algorithm>

using synapsys::utils::appDataDir;

namespace synapsys::network {

ServerManager::ServerManager(const QString& filePath) : path(filePath) {
    load();
}

model::SavedServer ServerManager::add(const QString& name, const QString& host, quint16 port) {
    model::SavedServer s;
    s.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    s.name = synapsys::text::serverName(name);
    s.host = host;
    s.port = port;
    servers_.push_back(s);
    save();
    return s;
}

model::SavedServer ServerManager::addWithId(const QString& id, const QString& name, const QString& host, quint16 port) {
    model::SavedServer s;
    s.id = id;
    s.name = synapsys::text::serverName(name);
    s.host = host;
    s.port = port;
    servers_.push_back(s);
    save();
    return s;
}

bool ServerManager::setOrder(const QStringList& ids) {
    QVector<model::SavedServer> ordered;
    ordered.reserve(servers_.size());
    for (const QString& id : ids)
        for (const auto& s : std::as_const(servers_))
            if (s.id == id && std::none_of(ordered.cbegin(), ordered.cend(), [&](const auto& o) { return o.id == id; })) ordered.append(s);
    for (const auto& s : std::as_const(servers_))
        if (!ids.contains(s.id)) ordered.append(s);

    bool same = ordered.size() == servers_.size();
    for (qsizetype i = 0; same && i < ordered.size(); ++i) same = ordered.at(i).id == servers_.at(i).id;
    if (same) return false;

    servers_ = ordered;
    save();
    return true;
}

void ServerManager::remove(const QString& id) {
    servers_.erase(std::remove_if(servers_.begin(), servers_.end(), [&](const auto& s) { return s.id == id;}), servers_.end());
    save();
}

bool ServerManager::find(const QString& id, model::SavedServer& out) const {
    for (const auto& s : servers_) {
        if (s.id == id) { out = s; return true;}
    }
    return false;
}

bool ServerManager::setIcon(const QString& id, const QString& iconBase64) {
    // Signed by the server, but its to choose: not kept at any size.
    if (iconBase64.size() > kMaxIconBase64) return false;

    for (auto& s : servers_) {
        if (s.id != id) continue;
        if (s.iconBase64 == iconBase64) return false;

        s.iconBase64 = iconBase64;
        save();
        return true;
    }
    return false;
}

bool ServerManager::setName(const QString& id, const QString& name) {
    if (name.isEmpty()) return false;

    for (auto& s : servers_) {
        if (s.id != id) continue;
        if (s.name == name) return false;

        s.name = name;
        save();
        return true;
    }
    return false;
}

bool ServerManager::setApoptosisArmed(const QString& id, bool armed) {
    for (auto& s : servers_) {
        if (s.id != id) continue;
        const int now = armed ? 1 : 0;
        if (s.apoptosis == now) return false;
        s.apoptosis = now;
        save();
        return true;
    }
    return false;
}

// --- Persistence ---

QString ServerManager::defaultPath() {
    return appDataDir() + "/saved_servers.json";
}

void ServerManager::load() {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return;

    QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    for (const auto& v : arr) {
        QJsonObject o = v.toObject();
        model::SavedServer s;
        s.id = o["id"].toString();
        // Cleaned again on the way in: the file is only as trustworthy as the disk.
        s.name = synapsys::text::serverName(o["name"].toString());
        s.host = o["host"].toString();
        // Out of range is automatic, not wrapped round to some other port.
        const int port = o["port"].toInt();
        s.port = port > 0 && port <= 65535 ? static_cast<quint16>(port) : 0;
        s.iconBase64 = o["icon"].toString();
        // Not known until a handshake says, for a server saved before it was asked.
        s.apoptosis = o.contains("apoptosis") ? (o["apoptosis"].toBool() ? 1 : 0) : -1;
        servers_.push_back(s);
    }
}

void ServerManager::save() const {
    QJsonArray arr;
    for (const auto& s : servers_) {
        QJsonObject o;
        o["id"] = s.id;
        o["name"] = s.name;
        o["host"] = s.host;
        o["port"] = s.port;
        o["icon"] = s.iconBase64;
        if (s.apoptosis >= 0) o["apoptosis"] = s.apoptosis == 1;
        arr.append(o);
    }

    // Whole or not at all, and the owner's alone.
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    if (f.commit()) synapsys::utils::makePrivateFile(path);
}

} // namespace synapsys::network
