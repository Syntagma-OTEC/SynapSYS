#include "UsersTreeModel.h"
#include <algorithm>
#include <QJsonDocument>

UsersTreeModel::UsersTreeModel(QObject* parent) : QStandardItemModel(parent) {
    setColumnCount(1);

    adminLabel_ = tr("label.roleAdministrator");
    modLabel_ = tr("label.roleModerator");
    memberLabel_ = tr("label.roleMember");

    adminCategory_ = makeCategory(adminLabel_);
    modCategory_ = makeCategory(modLabel_);
    memberCategory_ = makeCategory(memberLabel_);

    appendRow(adminCategory_);
    appendRow(modCategory_);
    appendRow(memberCategory_);
}

QStandardItem *UsersTreeModel::makeCategory(const QString &label) {
    auto* item = new QStandardItem(label);
    item->setEditable(false);
    item->setSelectable(false);
    return item;
}

QStandardItem* UsersTreeModel::categoryFor(Role role) const {
    switch (role) {
        case Role::Administrator: return adminCategory_;
        case Role::Moderator: return modCategory_;
        case Role::Member: return memberCategory_;
    }
    return memberCategory_;
}

void UsersTreeModel::updateCategoryLabel(QStandardItem* category, const QString& baseLabel) {
    const int count = category->rowCount();
    category->setText(count > 0
        ? QStringLiteral("%1 - %2").arg(baseLabel).arg(count)
        : baseLabel);
}

void UsersTreeModel::addUserRow(const QJsonObject& u, UserStatus status) {
    QString username = u["username"].toString();
    if (username.isEmpty()) return;

    Role role = roleFromString(u["role"].toString());

    auto* item = new QStandardItem(username);
    item->setEditable(false);
    item->setSelectable(false);
    item->setData(username, UsernameRole);
    item->setData(u["profilePicture"].toString(), AvatarBase64Role);
    item->setData(u["avatarHash"].toString(), AvatarHashRole);
    item->setData(static_cast<int>(status), StatusRole);
    item->setData(u["userId"].toString().toLongLong(), UserIdRole);
    item->setData(u["dmMailboxOn"].toBool(true), MailboxEnabledRole);

    categoryFor(role)->appendRow(item);
}

void UsersTreeModel::sortCategoryChildren(QStandardItem* category) {
    QList<QStandardItem*> rows;
    while (category->rowCount() > 0)
        rows.append(category->takeRow(0).first());

    std::sort(rows.begin(), rows.end(), [](QStandardItem* a, QStandardItem* b) {
        int sa = a->data(StatusRole).toInt();
        int sb = b->data(StatusRole).toInt();
        if (sa != sb) return sa < sb;
        return a->data(UsernameRole).toString().compare(b->data(UsernameRole).toString(), Qt::CaseInsensitive) < 0;
    });

    for (auto* item : rows)
        category->appendRow(item);
}

void UsersTreeModel::updateFromJson(const QJsonObject &obj) {
    const QByteArray raw = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const size_t signature = qHash(raw);
    if (signature == lastSignature_) return; // roster unchanged since last update
    lastSignature_ = signature;

    for (auto* cat : {adminCategory_, modCategory_, memberCategory_})
        cat->removeRows(0, cat->rowCount());

    for (const auto& v : obj["activeUsers"].toArray()) {
        if (!v.isObject()) continue;
        addUserRow(v.toObject(), UserStatus::Online);
    }

    for (const auto& v : obj["inactiveUsers"].toArray()) {
        if (!v.isObject()) continue;
        QJsonObject u = v.toObject();
        bool stillActive = u["isActive"].toBool(true);
        addUserRow(u, stillActive ? UserStatus::Offline : UserStatus::Banned);
    }

    for (auto* cat : {adminCategory_, modCategory_, memberCategory_})
        sortCategoryChildren(cat);

    updateCategoryLabel(adminCategory_, adminLabel_);
    updateCategoryLabel(modCategory_, modLabel_);
    updateCategoryLabel(memberCategory_, memberLabel_);

    emit treeRebuilt();
}

