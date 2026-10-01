#include "ServerManager.h"
#include "src/utils/AppPaths.h"
#include "src/utils/TextSanitize.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>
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

void ServerManager::setIcon(const QString& id, const QString& iconBase64) {
    for (auto& s : servers_) {
        if (s.id == id) {
            s.iconBase64 = iconBase64;
            save();
            return;
        }
    }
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
        // Cleaned again on the way in: a list saved by an older client kept
        // whatever the server announced, line breaks and all.
        s.name = synapsys::text::serverName(o["name"].toString());
        s.host = o["host"].toString();
        s.port = static_cast<quint16>(o["port"].toInt());
        s.iconBase64 = o["icon"].toString();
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
        arr.append(o);
    }
    // Whole or not at all, and the owner's alone.
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    if (f.commit()) synapsys::utils::makePrivateFile(path);
}

} // namespace synapsys::network
