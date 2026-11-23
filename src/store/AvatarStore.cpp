#include "AvatarStore.h"

#include "src/model/User.h"
#include "src/platform/AppPaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <QRegularExpression>

#include <algorithm>

using synapsys::model::User;

namespace synapsys::utils {

namespace {
    /**
     * @brief Whether a hash is one the store will use as a file name.
     *
     * The name comes from the server, in rosters and profiles: anything but
     * the 64 hex digits of a checksum is refused before it can reach the
     * file system, where "../" would mean something.
     */
    bool isAvatarHash(const QString& hash) {
        static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{64}\\z"));
        return shape.match(hash).hasMatch();
    }
}

AvatarStore& AvatarStore::instance() {
    static AvatarStore store;
    return store;
}

QString AvatarStore::directory() {
    if (dir_.isEmpty()) {
        dir_ = appDataDir() + QStringLiteral("/avatars");
        makePrivateDir(dir_);
    }

    if (!pruned_) {
        pruned_ = true;
        pruneToBudget(dir_);
    }

    return dir_;
}

QString AvatarStore::get(const QString& hash) {
    if (!isAvatarHash(hash)) return {};

    if (const QString* cached = memory_.object(hash)) return *cached;
    if (knownAbsent_.contains(hash)) return {};

    QFile file(directory() + QLatin1Char('/') + hash);
    // One too large was not written by put(); it is not read whole either.
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxEntryBase64) {
        knownPresent_.remove(hash);
        rememberAbsent(hash);
        return {};
    }

    const QString base64 = QString::fromLatin1(file.read(kMaxEntryBase64));
    file.close();

    // The file name is the checksum, so verifying is what makes the name mean
    // anything: a truncated write would otherwise be served as that image forever.
    if (User::avatarHashOf(base64) != hash) {
        QFile::remove(file.fileName());
        knownPresent_.remove(hash);
        rememberAbsent(hash);
        return {};
    }

    memory_.insert(hash, new QString(base64), base64.size());
    rememberPresent(hash);
    return base64;
}

bool AvatarStore::holds(const QString& hash) {
    if (!isAvatarHash(hash)) return false;
    if (memory_.contains(hash) || knownPresent_.contains(hash)) return true;
    if (knownAbsent_.contains(hash)) return false;

    // One stat, then remembered either way.
    const QFileInfo info(directory() + QLatin1Char('/') + hash);
    if (info.isFile() && info.size() > 0 && info.size() <= kMaxEntryBase64) {
        rememberPresent(hash);
        return true;
    }
    rememberAbsent(hash);
    return false;
}

bool AvatarStore::put(const QString& hash, const QString& base64) {
    if (!isAvatarHash(hash) || base64.isEmpty() || base64.size() > kMaxEntryBase64) return false;
    if (User::avatarHashOf(base64) != hash) return false;

    memory_.insert(hash, new QString(base64), base64.size());
    knownAbsent_.remove(hash);
    rememberPresent(hash);

    const QString path = directory() + QLatin1Char('/') + hash;
    const bool existed = QFileInfo::exists(path);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return true; // usable this run, just not the next
    file.write(base64.toLatin1());
    if (!file.commit()) return true;
    makePrivateFile(path);

    // A running total, so a server sending picture after picture cannot fill
    // the disk between one session's prune and the next.
    if (!existed) diskBytes_ += base64.size();
    if (diskBytes_ > kMaxBytes) pruneToBudget(dir_);

    return true;
}

void AvatarStore::eraseAll() {
    memory_.clear();
    knownAbsent_.clear();
    knownPresent_.clear();
    diskBytes_ = 0;

    QDir dir(directory());
    for (const QString& name : dir.entryList(QDir::Files | QDir::Hidden | QDir::System))
        QFile::remove(dir.absoluteFilePath(name));
}

void AvatarStore::rememberAbsent(const QString& hash) {
    if (knownAbsent_.size() >= kMaxKnownAbsent) knownAbsent_.clear();
    knownAbsent_.insert(hash);
}

void AvatarStore::rememberPresent(const QString& hash) {
    if (knownPresent_.size() >= kMaxKnownAbsent) knownPresent_.clear();
    knownPresent_.insert(hash);
}

QSet<QString> AvatarStore::missing(const QSet<QString>& wanted) {
    QSet<QString> out;
    for (const QString& hash : wanted) {
        if (!hash.isEmpty() && !holds(hash))
            out.insert(hash);
    }
    return out;
}

void AvatarStore::pruneToBudget(const QString& dir) {
    QFileInfoList files = QDir(dir).entryInfoList(QDir::Files, QDir::NoSort);

    qint64 total = 0;
    for (const QFileInfo& info : files) total += info.size();
    diskBytes_ = total;
    if (total <= kMaxBytes) return;

    std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) {
        // Modification time, not access time: relatime makes atime a rough lie on
        // most Linux mounts.
        return a.lastModified() < b.lastModified();
    });

    for (const QFileInfo& info : files) {
        if (total <= kMaxBytes) break;
        const qint64 size = info.size();
        if (QFile::remove(info.absoluteFilePath())) total -= size;
    }
    diskBytes_ = total;

    // Some of what was on disk is gone: asked again when next wanted.
    knownPresent_.clear();
}

} // namespace synapsys::utils
