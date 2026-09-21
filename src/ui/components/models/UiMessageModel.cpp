#include "UiMessageModel.h"

UiMessageModel::UiMessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
    loadProfilePictureCache();

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    connect(m_saveTimer, &QTimer::timeout, this, &UiMessageModel::saveProfilePictureCache);
}

UiMessageModel::~UiMessageModel() {
    if (m_saveTimer && m_saveTimer->isActive()) {
        m_saveTimer->stop();
        saveProfilePictureCache();
    }
}

int UiMessageModel::rowCount(const QModelIndex &parent) const {
    Q_UNUSED(parent);
    return m_messages.size();
}

QMap<QString, QString> UiMessageModel::profilePictureCacheMap() const {
    QMap<QString, QString> result;
    for (auto it = profilePictureCache.constBegin(); it != profilePictureCache.constEnd(); ++it)
        result.insert(it.key(), it.value());
    return result;
}

void UiMessageModel::refreshProfilePictures() {
    emit dataChanged(index(0), index(rowCount() - 1), {ProfilePictureRole});
}

QString UiMessageModel::displayNameFor(const Message& msg) const {
    // Fall back to the stored name for anything predating user ids, and for
    // system messages that have no author.
    if (msg.userId() == 0) return msg.username();
    return currentNameByUserId_.value(msg.userId(), msg.username());
}

void UiMessageModel::setUserNames(const QHash<quint64, QString>& namesByUserId) {
    bool changed = false;
    for (auto it = namesByUserId.constBegin(); it != namesByUserId.constEnd(); ++it) {
        if (it.key() == 0 || it.value().isEmpty()) continue;
        if (currentNameByUserId_.value(it.key()) == it.value()) continue;
        currentNameByUserId_[it.key()] = it.value();
        changed = true;
    }

    if (!changed || rowCount() == 0) return;

    // The avatar is looked up by the resolved name, so both roles move together.
    emit dataChanged(index(0), index(rowCount() - 1), {UsernameRole, ProfilePictureRole});
}

void UiMessageModel::setProfilePictureCache(const QMap<QString, QString>& cache) {
    bool changed = false;
    for (auto it = cache.constBegin(); it != cache.constEnd(); ++it) {
        if (it.key().isEmpty() || it.value().isEmpty()) continue;

        auto existing = profilePictureCache.constFind(it.key());
        if (existing == profilePictureCache.constEnd() || existing.value() != it.value()) {
            profilePictureCache[it.key()] = it.value();
            changed = true;
        }
    }

    if (!changed) return; // avoid a disk write + full-model dataChanged for a no-op update

    scheduleProfilePictureCacheSave();
    emit dataChanged(index(0), index(rowCount() - 1), {ProfilePictureRole});
}

QVariant UiMessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_messages.size()) {
        return QVariant();
    }

    const Message &msg = m_messages[index.row()];
    switch(role) {
        case UsernameRole: return displayNameFor(msg);
    case ContentRole: return msg.content();
    case TimestampRole: return msg.timestamp().toString("dd.MM.yyyy HH:mm");
    case ProfilePictureRole: return profilePictureCache.value(displayNameFor(msg), QString());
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

void UiMessageModel::setMessages(const QList<Message> &messages) {
    beginResetModel();
    m_messages = messages;
    endResetModel();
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
    m_messages = messages + m_messages;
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

void UiMessageModel::scheduleProfilePictureCacheSave() {
    m_saveTimer->start(1000); // restarts the countdown on every call — write happens ~1s after the last update in a burst
}