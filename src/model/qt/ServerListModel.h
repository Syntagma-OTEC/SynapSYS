/**
 * @file ServerListModel.h
 * @brief List model over ServerManager's saved servers, for the Discord-style server rail.
 * @author SashexSRB
 */
#pragma once

#include <QAbstractListModel>
#include "../../network/ServerManager.h"

namespace nerv::ui {
    class ServerListModel : public QAbstractListModel {
        Q_OBJECT
    public:
        enum Roles {
            IdRole = Qt::UserRole + 1,
            NameRole,
            IconRole,
            HostRole,
            PortRole,
        };

        explicit ServerListModel(nerv::network::ServerManager& manager, QObject* parent = nullptr)
            : QAbstractListModel(parent), manager_(manager) {
        }

        int rowCount(const QModelIndex& parent = QModelIndex()) const override {
            Q_UNUSED(parent)
            return servers_.size();
        }

        QVariant data(const QModelIndex& index, int role) const override {
            if (!index.isValid() || index.row() >= servers_.size()) return QVariant();
            const auto& s = servers_.at(index.row());
            switch (role) {
                case IdRole:    return s.id;
                case NameRole:  return s.name;
                case IconRole:  return s.iconBase64;
                case HostRole:  return s.host;
                case PortRole:  return s.port;
                default: return QVariant();
            }
        }

        void refresh() {
            beginResetModel();
            servers_ = manager_.servers();
            endResetModel();
        }

        nerv::model::SavedServer at(int row) const {
            return row >= 0 && row < servers_.size() ? servers_.at(row) : nerv::model::SavedServer();
        }

        int rowForId(const QString& id) const {
            for (int i = 0; i < servers_.size(); ++i)
                if (servers_.at(i).id == id) return i;

            return -1;
        }
    private:
        nerv::network::ServerManager& manager_;
        QVector<nerv::model::SavedServer> servers_;
    };
}