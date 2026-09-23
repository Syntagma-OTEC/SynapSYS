#pragma once

#include <QStandardItemModel>
#include <QJsonObject>
#include <QJsonArray>
#include "src/model/Role.h"

using synapsys::model::Role;
using synapsys::model::roleFromString;

class UsersTreeModel : public QStandardItemModel {
    Q_OBJECT
public:
    enum UserDataRoles {
        UsernameRole = Qt::UserRole + 1,
        AvatarBase64Role,
        AvatarHashRole,
        StatusRole,
        UserIdRole,
        MailboxEnabledRole,
    };

    enum class UserStatus {
        Online = 0,
        Offline = 1,
        Banned = 2
    };

    explicit UsersTreeModel(QObject *parent = nullptr);

    void updateFromJson(const QJsonObject& userObj);

signals:
    void treeRebuilt();

private:
    QStandardItem* adminCategory_ = nullptr;
    QStandardItem* modCategory_ = nullptr;
    QStandardItem* memberCategory_ = nullptr;

    QString adminLabel_;
    QString modLabel_;
    QString memberLabel_;

    // Signature of the last-applied roster payload. MAGIC_USER_LIST_UPDATE can
    // arrive frequently with unchanged content (e.g. periodic heartbeats); we
    // skip the full removeRows/rebuild/sort/relayout cycle when nothing
    // actually changed.
    size_t lastSignature_ = 0;

    QStandardItem* makeCategory(const QString& label);
    QStandardItem* categoryFor(Role role) const;
    void updateCategoryLabel(QStandardItem* category, const QString& baseLabel);
    void addUserRow(const QJsonObject& userObj, UserStatus status);
    void sortCategoryChildren(QStandardItem* category);
};