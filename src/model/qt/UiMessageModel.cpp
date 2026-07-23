#include "UiMessageModel.h"

UiMessageModel::UiMessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
    loadProfilePictureCache();
}

int UiMessageModel::rowCount(const QModelIndex &parent) const {
    Q_UNUSED(parent);
    return m_messages.size();
}

QMap<QString, QString> UiMessageModel::profilePictureCacheMap() const {
    return profilePictureCache;
}

void UiMessageModel::refreshProfilePictures() {
    emit dataChanged(index(0), index(rowCount() - 1), {ProfilePictureRole});
}

void UiMessageModel::setProfilePictureCache(const QMap<QString, QString>& cache) {
    // Update existing cache instead of overwriting
    for (auto it = cache.constBegin(); it != cache.constEnd(); ++it) {
        if (!it.key().isEmpty() && !it.value().isEmpty()) {
            profilePictureCache[it.key()] = it.value();
        }
    }
    saveProfilePictureCache(); // Save updated cache to file
    // Emit dataChanged to refresh views that depend on ProfilePictureRole
    emit dataChanged(index(0), index(rowCount() - 1), {ProfilePictureRole});
}

QVariant UiMessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_messages.size()) {
        return QVariant();
    }

    const Message &msg = m_messages[index.row()];
    switch(role) {
    case UsernameRole: return msg.username();
    case ContentRole: return msg.content();
    case TimestampRole: return msg.timestamp().toString("dd.MM.yyyy HH:mm");
    case ProfilePictureRole: return profilePictureCache.value(msg.username(), QString());
    case MessageIdRole:  return msg.id();
    case EditedRole:     return msg.edited();
    case DeletedRole:    return msg.deleted();
    case AuthorRoleRole: return msg.authorRole();
    default: return QVariant();
    }
}

void UiMessageModel::addMessage(const Message &msg) {
    beginInsertRows(QModelIndex(), m_messages.size(), m_messages.size());
    m_messages.append(msg);
    endInsertRows();
}

void UiMessageModel::clear() {
    beginResetModel();
    m_messages.clear();
    endResetModel();
}

void UiMessageModel::loadProfilePictureCache() {
    QFile file("profilePictureCache.cch");
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return; // File doesn't exist or can't be opened; start with empty cache
    }

    QTextStream in(&file);
    while (!in.atEnd()) {
        QString line = in.readLine();
        if (line.isEmpty()) continue;

        int sep = line.indexOf('\t'); // find first colon only
        if (sep < 1) continue;

        QString key = line.left(sep);
        QString value = line.mid(sep + 1); // everything after first colon

        if (!key.isEmpty() && !value.isEmpty())
            profilePictureCache[key] = value;
    }

    file.close();
}

void UiMessageModel::saveProfilePictureCache() {
    QFile file("profilePictureCache.cch");
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return; // Cannot open file for writing
    }

    QTextStream out(&file);
    for (auto it = profilePictureCache.constBegin(); it != profilePictureCache.constEnd(); ++it) {
        if (!it.key().isEmpty() && !it.value().isEmpty()) {
            out << it.key() << "\t" << it.value() << "\n";
        }
    }
    file.close();
}

void UiMessageModel::prependMessages(const QList<Message>& messages) {
    if (messages.isEmpty()) return;
    beginInsertRows(QModelIndex(), 0, messages.size() - 1);
    for (int i = messages.size() - 1; i >= 0; --i)
        m_messages.prepend(messages[i]);
    endInsertRows();
}

void UiMessageModel::editMessage(const QString& messageId, const QString& newContent) {
    for (int i = 0; i < m_messages.size(); ++i) {
        if (m_messages[i].id() == messageId) {
            m_messages[i].setContent(newContent);
            m_messages[i].setEdited(true);
            m_messages[i].setEditedAt(QDateTime::currentDateTime());
            QModelIndex idx = index(i);
            emit dataChanged(idx, idx, {ContentRole, EditedRole});
            return;
        }
    }
}

void UiMessageModel::deleteMessage(const QString& messageId, bool hard) {
    for (int i = 0; i < m_messages.size(); ++i) {
        if (m_messages[i].id() == messageId) {
            if (hard) {
                beginRemoveRows(QModelIndex(), i, i);
                m_messages.removeAt(i);
                endRemoveRows();
            } else {
                m_messages[i].setDeleted(true);
                m_messages[i].setContent(QString());
                QModelIndex idx = index(i);
                emit dataChanged(idx, idx, {ContentRole, DeletedRole});
            }
            return;
        }
    }
}

QString UiMessageModel::oldestMessageId() const {
    return m_messages.isEmpty() ? QString() : m_messages.first().id();
}
