#include "MessageContext.h"
#include "src/model/Ids.h"

#include <algorithm>

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QPointer>
#include <QSaveFile>
#include <QTextStream>
#include <QThreadPool>
#include <QTimer>

#include "src/media/AnimatedPicture.h"
#include "src/model/User.h"
#include "src/platform/AppPaths.h"
#include "src/shared/UsernamePolicy.h"

namespace {
    /** @brief The largest avatar the server takes, as base64. */
    constexpr qsizetype kMaxAvatarBase64 = (synapsys::utils::AnimatedPicture::kMaxAvatarBytes + 2) / 3 * 4;

    /** @brief Whether an entry may go into the avatar cache. */
    bool fitsAvatarCache(const QString& username, const QString& base64) {
        return synapsys::utils::isValidUsername(username) && !base64.isEmpty() && base64.size() <= kMaxAvatarBase64
            && !base64.contains(QLatin1Char('\t')) && !base64.contains(QLatin1Char('\n')) && !base64.contains(QLatin1Char('\r'));
    }

    /** @brief The avatar cache files, read and written on worker threads one at a time: off the GUI thread. */
    QMutex& avatarFileLock() {
        static QMutex lock;
        return lock;
    }

    /** @brief Files being read now, by path, so none is written over before it is in; GUI thread only. */
    QHash<QString, int>& avatarFilesLoading() {
        static QHash<QString, int> loading;
        return loading;
    }

    /** @brief Reads one cache file, held to the same rules as what comes in. Any thread. */
    QHash<QString, QString> readAvatarFile(const QString& path, int most) {
        const QMutexLocker hold(&avatarFileLock());
        QHash<QString, QString> out;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return out; // none yet

        QTextStream in(&file);
        while (!in.atEnd() && out.size() < most) {
            const QString line = in.readLine(kMaxAvatarBase64 + 64);
            const qsizetype sep = line.indexOf(QLatin1Char('\t'));
            if (sep < 1) continue;

            const QString key = line.left(sep);
            const QString value = line.mid(sep + 1);
            if (fitsAvatarCache(key, value)) out.insert(key, value);
        }
        return out;
    }

    /** @brief Writes one cache file whole or not at all: a write cut short leaves the last good file. Any thread. */
    void writeAvatarFile(const QString& path, const QHash<QString, QString>& cache) {
        const QMutexLocker hold(&avatarFileLock());
        synapsys::utils::makePrivateDir(QFileInfo(path).absolutePath());

        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return;

        QTextStream out(&file);
        for (auto it = cache.constBegin(); it != cache.constEnd(); ++it)
            if (fitsAvatarCache(it.key(), it.value())) out << it.key() << "\t" << it.value() << "\n";
        out.flush();

        if (file.commit()) synapsys::utils::makePrivateFile(path);
    }
}

MessageContext::MessageContext() {
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    connect(m_saveTimer, &QTimer::timeout, this, &MessageContext::saveProfilePictureCache);
}

MessageContext::~MessageContext() {
    if (m_saveTimer->isActive()) {
        m_saveTimer->stop();
        saveProfilePictureCache();
    }
}

void MessageContext::setUserNames(const QHash<quint64, QString>& namesByUserId, const QHash<quint64, QString>& displayNamesByUserId,
                                  const QHash<quint64, synapsys::ui::ServerFace>& serversByUserId) {
    serverByUserId_ = serversByUserId;
    // The member list is every account there is, so it replaces what was
    // known: an id that has left it belongs to a deleted account.
    QHash<quint64, QString> names;
    for (auto it = namesByUserId.constBegin(); it != namesByUserId.constEnd(); ++it)
        if (it.key() != 0 && !it.value().isEmpty()) names.insert(it.key(), it.value());

    // Only for accounts there are.
    QHash<quint64, QString> shown;
    for (auto it = displayNamesByUserId.constBegin(); it != displayNamesByUserId.constEnd(); ++it)
        if (names.contains(it.key()) && !it.value().isEmpty()) shown.insert(it.key(), it.value());

    const bool changed = !rosterKnown_ || names != currentNameByUserId_ || shown != displayNameByUserId_;
    currentNameByUserId_ = names;
    displayNameByUserId_ = shown;
    rosterKnown_ = true;
    if (!changed) return;

    // Mentions name people too: what is laid out from them is redone.
    textGeneration_ = nextRevision();
    emit namesChanged();
}

void MessageContext::setUserRoles(const QHash<quint64, QVector<quint64>>& rolesByUserId) {
    if (rolesByUserId_ == rolesByUserId) return;
    rolesByUserId_ = rolesByUserId;
    authorColours_.clear();
    emit colorsChanged();
}

namespace {
    /** @return Whether two role lists are the same, every field of every role. */
    bool sameRoles(const QVector<synapsys::model::RoleDef>& a, const QVector<synapsys::model::RoleDef>& b) {
        return std::equal(a.cbegin(), a.cend(), b.cbegin(), b.cend(), [](const auto& x, const auto& y) {
            return x.id == y.id && x.name == y.name && x.color == y.color && x.position == y.position
                && x.permissions == y.permissions && x.hoist == y.hoist && x.mentionable == y.mentionable && x.divider == y.divider;
        });
    }
}

void MessageContext::setRoles(const QVector<synapsys::model::RoleDef>& roles) {
    // The same list again, as a second list following this one is handed on every change: nothing to redo.
    if (sameRoles(roles_, roles)) return;
    roles_ = roles;
    authorColours_.clear();

    // Role mentions show their names and colours; what a role allows decides what this account may press.
    textGeneration_ = nextRevision();
    accountGeneration_ = textGeneration_;
    emit colorsChanged();
}

QColor MessageContext::authorColor(quint64 userId) const {
    if (userId == 0 || roles_.isEmpty()) return {};
    if (auto it = authorColours_.constFind(userId); it != authorColours_.constEnd()) return *it;

    // The highest role with a colour colours the name.
    const auto heldIt = rolesByUserId_.constFind(userId);
    const QVector<quint64> none;
    const QVector<quint64>& held = heldIt == rolesByUserId_.constEnd() ? none : *heldIt;
    const quint32 colour = synapsys::model::topRoleColor(roles_, held);
    const QColor best = colour ? QColor::fromRgb(colour) : QColor();

    // One per author: held to the roster's size, which bounds the ids that have roles.
    if (authorColours_.size() > 4 * kMaxCachedAvatars) authorColours_.clear();
    authorColours_.insert(userId, best);
    return best;
}

void MessageContext::setOwnUserId(quint64 userId) {
    if (ownUserId_ == userId) return;
    ownUserId_ = userId;
    accountGeneration_ = nextRevision();
    emit accountChanged();
}

void MessageContext::setOwnRoles(const QVector<quint64>& roles) {
    if (ownRoles_ == roles) return;
    ownRoles_ = roles;
    accountGeneration_ = nextRevision();
    emit accountChanged();
}

QString MessageContext::nameForUserId(quint64 userId) const {
    const QString name = displayNameByUserId_.value(userId, currentNameByUserId_.value(userId));
    if (!name.isEmpty()) return name;

    const bool deleted = userId == synapsys::model::User::kDeletedUserId || rosterKnown_;
    return deleted ? QCoreApplication::translate("UiMessageModel", "label.deletedUser") : QCoreApplication::translate("UiMessageModel", "label.unknownUser");
}

QString MessageContext::nameForChannelId(quint64 channelId) const {
    const QString name = channelNames_.value(QString::number(channelId));
    return name.isEmpty() ? QCoreApplication::translate("UiMessageModel", "label.unknownChannel") : name;
}

QString MessageContext::nameForRoleId(quint64 roleId) const {
    for (const synapsys::model::RoleDef& r : roles_)
        if (r.id == roleId) return r.name;
    return QCoreApplication::translate("UiMessageModel", "label.deletedRole");
}

QColor MessageContext::colorForRoleId(quint64 roleId) const {
    for (const synapsys::model::RoleDef& r : roles_)
        if (r.id == roleId) return r.color ? QColor::fromRgb(r.color) : QColor();
    return {};
}

synapsys::model::NamedIds MessageContext::channelList() const {
    synapsys::model::NamedIds out;
    for (auto it = channelNames_.constBegin(); it != channelNames_.constEnd(); ++it)
        out.append({ it.value(), it.key().toULongLong() });
    return out;
}

void MessageContext::setChannelNames(const QHash<QString, QString>& namesById) {
    if (channelNames_ == namesById) return;
    channelNames_ = namesById;
    textGeneration_ = nextRevision();
    emit channelsChanged();
}

QMap<QString, QString> MessageContext::profilePictureCacheMap() const {
    QMap<QString, QString> result;
    for (auto it = profilePictureCache.constBegin(); it != profilePictureCache.constEnd(); ++it)
        result.insert(it.key(), it.value());
    return result;
}

void MessageContext::setProfilePictureCache(const QMap<QString, QString>& cache) {
    bool changed = false;
    for (auto it = cache.constBegin(); it != cache.constEnd(); ++it) {
        if (!fitsAvatarCache(it.key(), it.value())) continue;

        auto existing = profilePictureCache.constFind(it.key());
        if (existing == profilePictureCache.constEnd() && profilePictureCache.size() >= kMaxCachedAvatars) continue;
        if (existing == profilePictureCache.constEnd() || existing.value() != it.value()) {
            profilePictureCache[it.key()] = it.value();
            changed = true;
        }
    }

    if (!changed) return; // no disk write and no repaint for a no-op update

    scheduleProfilePictureCacheSave();
    emit avatarsChanged();
}

QString MessageContext::profilePictureCachePath(const QString& serverTag) {
    if (!synapsys::model::ids::isTag(serverTag)) return {};

    // Under the app's own data, not wherever the process happened to start.
    return synapsys::utils::appDataDir() + QStringLiteral("/profilePictures/") + serverTag + QStringLiteral(".cch");
}

void MessageContext::setAvatarScope(const QString& serverTag) {
    if (serverTag == avatarScope_) return;

    // What the old one learned is written out under its own name first.
    if (m_saveTimer->isActive()) {
        m_saveTimer->stop();
        saveProfilePictureCache();
    }

    // Unscoped is this login before its server was known: what it learned
    // is the new server's. Anything else is another server's, and goes.
    const QHash<QString, QString> carried = avatarScope_.isEmpty() ? profilePictureCache : QHash<QString, QString>();
    avatarScope_ = serverTag;
    profilePictureCache.clear();
    loadProfilePictureCache();

    for (auto it = carried.constBegin(); it != carried.constEnd(); ++it)
        if (profilePictureCache.size() < kMaxCachedAvatars || profilePictureCache.contains(it.key()))
            profilePictureCache.insert(it.key(), it.value());

    if (!carried.isEmpty()) scheduleProfilePictureCacheSave();
    emit avatarsChanged();
}

void MessageContext::loadProfilePictureCache() {
    // The one file every server once shared goes: its names were not told apart by server.
    QFile::remove(synapsys::utils::appDataDir() + QStringLiteral("/profilePictureCache.cch"));

    const QString path = profilePictureCachePath(avatarScope_);
    if (path.isEmpty()) return;

    // Read on a worker and merged when it is in. What was learned meanwhile is
    // newer than the file and stays; a scope changed meanwhile takes nothing.
    ++avatarFilesLoading()[path];
    const QPointer<MessageContext> self(this);
    const QString scope = avatarScope_;
    const int most = kMaxCachedAvatars;
    QThreadPool::globalInstance()->start([self, path, scope, most] {
        QHash<QString, QString> read = readAvatarFile(path, most);
        QCoreApplication* app = QCoreApplication::instance();
        if (!app) return;

        QMetaObject::invokeMethod(app, [self, path, scope, read = std::move(read)] {
            if (--avatarFilesLoading()[path] <= 0) avatarFilesLoading().remove(path);
            if (!self || self->avatarScope_ != scope || read.isEmpty()) return;

            bool added = false;
            for (auto it = read.constBegin(); it != read.constEnd(); ++it) {
                if (self->profilePictureCache.contains(it.key()) || self->profilePictureCache.size() >= kMaxCachedAvatars) continue;
                self->profilePictureCache.insert(it.key(), it.value());
                added = true;
            }
            if (!added) return;

            emit self->avatarsChanged();
        }, Qt::QueuedConnection);
    });
}

void MessageContext::saveProfilePictureCache() {
    const QString path = profilePictureCachePath(avatarScope_);
    if (path.isEmpty()) return;

    // Not over a file still being read: what it holds is not in the cache yet.
    if (avatarFilesLoading().value(path) > 0) {
        scheduleProfilePictureCacheSave();
        return;
    }

    // Written from a copy on a worker; the application waits for it before it ends.
    const QHash<QString, QString> cache = profilePictureCache;
    QThreadPool::globalInstance()->start([path, cache] { writeAvatarFile(path, cache); });
}

void MessageContext::scheduleProfilePictureCacheSave() {
    m_saveTimer->start(1000); // restarts the countdown on every call, write happens ~1s after the last update in a burst
}

quint64 MessageContext::nextRevision() {
    // Shared by every list, so a delegate never takes one list's row for another's.
    static quint64 last = 0;
    return ++last;
}
