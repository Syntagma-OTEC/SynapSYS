/**
 * @file ServerManager.h
 * @brief Manages the client's list of saved server connections.
 * @author SashexSRB
 */

#pragma once

#include "../model/SavedServer.h"
#include <QVector>
#include <QString>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QStandardPaths>
#include <QDir>
#include <QUuid>
#include <algorithm>

namespace nerv::network {
    class ServerManager {
    public:
        explicit ServerManager(const QString& filePath = defaultPath()) : path(filePath) {
            load();
        }

        QVector<nerv::model::SavedServer> servers() const { return servers_; }

        nerv::model::SavedServer add(const QString& name, const QString& host, quint16 port) {
            nerv::model::SavedServer s;
            s.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            s.name = name;
            s.host = host;
            s.port = port;
            servers_.push_back(s);
            save();
            return s;
        }

        /** Persists an entry with a pre-generated id (used when the id was created before the server's name was known). */
        nerv::model::SavedServer addWithId(const QString& id, const QString& name, const QString& host, quint16 port, const QString& iconBase64 = "") {
            nerv::model::SavedServer s;
            s.id = id;
            s.name = name;
            s.host = host;
            s.port = port;
            s.iconBase64 = iconBase64;
            servers_.push_back(s);
            save();
            return s;
        }

        void remove(const QString& id) {
            servers_.erase(std::remove_if(servers_.begin(), servers_.end(), [&](const auto& s) { return s.id == id;}), servers_.end());
            save();
        }

        bool find(const QString& id, nerv::model::SavedServer& out) const {
            for (const auto& s : servers_) {
                if (s.id == id) { out = s; return true;}
            }
            return false;
        }

        void setIcon(const QString& id, const QString& iconBase64) {
            for (auto& s : servers_) {
                if (s.id == id) {
                    s.iconBase64 = iconBase64;
                    save();
                    return;
                }
            }
        }

    private:
        QString path;
        QVector<nerv::model::SavedServer> servers_;

        static QString defaultPath() {
            QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            QDir().mkpath(dir);
            return dir + "/saved_servers.json";
        }

        void load() {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return;
            QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
            for (const auto& v : arr) {
                QJsonObject o = v.toObject();
                nerv::model::SavedServer s;
                s.id = o["id"].toString();
                s.name = o["name"].toString();
                s.host = o["host"].toString();
                s.port = static_cast<quint16>(o["port"].toInt());
                s.iconBase64 = o["icon"].toString();
                servers_.push_back(s);
            }
        }

        void save() const {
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
            QFile f(path);
            if (f.open(QIODevice::WriteOnly))
                f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        }
    };
}
