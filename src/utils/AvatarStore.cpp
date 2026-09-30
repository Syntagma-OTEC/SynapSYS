#include "AvatarStore.h"

#include "src/model/User.h"
#include "src/utils/AppPaths.h"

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
        QDir().mkpath(dir_);
    }

    if (!pruned_) {
        pruned_ = true;
        pruneToBudget(dir_);
    }

    return dir_;
}

QString AvatarStore::get(const QString& hash) {
    if (!isAvatarHash(hash)) return {};

    auto cached = memory_.constFind(hash);
    if (cached != memory_.constEnd()) return cached.value();
    if (knownAbsent_.contains(hash)) return {};

    QFile file(directory() + QLatin1Char('/') + hash);
    if (!file.open(QIODevice::ReadOnly)) {
        knownAbsent_.insert(hash);
        return {};
    }

    const QString base64 = QString::fromLatin1(file.readAll());
    file.close();

    // The file name is the checksum, so verifying is what makes the name mean
    // anything: a truncated write would otherwise be served as that image forever.
    if (User::avatarHashOf(base64) != hash) {
        QFile::remove(file.fileName());
        knownAbsent_.insert(hash);
        return {};
    }

    memory_.insert(hash, base64);
    return base64;
}

bool AvatarStore::put(const QString& hash, const QString& base64) {
    if (!isAvatarHash(hash) || base64.isEmpty()) return false;
    if (User::avatarHashOf(base64) != hash) return false;

    memory_.insert(hash, base64);
    knownAbsent_.remove(hash);

    QSaveFile file(directory() + QLatin1Char('/') + hash);
    if (!file.open(QIODevice::WriteOnly)) return true; // usable this run, just not the next
    file.write(base64.toLatin1());
    file.commit();

    return true;
}

QSet<QString> AvatarStore::missing(const QSet<QString>& wanted) {
    QSet<QString> out;
    for (const QString& hash : wanted) {
        if (!hash.isEmpty() && get(hash).isEmpty())
            out.insert(hash);
    }
    return out;
}

void AvatarStore::pruneToBudget(const QString& dir) {
    QFileInfoList files = QDir(dir).entryInfoList(QDir::Files, QDir::NoSort);

    qint64 total = 0;
    for (const QFileInfo& info : files) total += info.size();
    if (total <= kMaxBytes) return;

    std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) {
        // Modification time, not access time: relatime makes atime a rough lie on
        // most Linux mounts.
        return a.lastModified() < b.lastModified();
    });

    for (const QFileInfo& info : files) {
        if (total <= kMaxBytes) break;
        const qint64 size = info.size();
        if (QFile::remove(info.absoluteFilePath()))
            total -= size;
    }
}

} // namespace synapsys::utils
