#include "AvatarStore.h"

#include "src/model/User.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

using synapsys::model::User;

namespace synapsys::utils {

AvatarStore& AvatarStore::instance() {
    static AvatarStore store;
    return store;
}

QString AvatarStore::directory() {
    if (dir_.isEmpty()) {
        // AppLocalData, not AppData: on Windows the latter roams, and there is
        // no reason to push everyone's profile pictures through a domain
        // profile sync.
        dir_ = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
             + QStringLiteral("/avatars");
        QDir().mkpath(dir_);
    }

    if (!pruned_) {
        pruned_ = true;
        pruneToBudget(dir_);
    }

    return dir_;
}

QString AvatarStore::get(const QString& hash) {
    if (hash.isEmpty()) return {};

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

    // The file name is the checksum, so this is not paranoia about the disk so
    // much as the only thing that makes the name meaningful. A truncated write
    // from a previous run would otherwise be served as that image forever.
    if (User::avatarHashOf(base64) != hash) {
        QFile::remove(file.fileName());
        knownAbsent_.insert(hash);
        return {};
    }

    memory_.insert(hash, base64);
    return base64;
}

bool AvatarStore::put(const QString& hash, const QString& base64) {
    if (hash.isEmpty() || base64.isEmpty()) return false;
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
        // Modification time, not access time: relatime makes atime a rough
        // lie on most Linux mounts, and here it would be the difference
        // between evicting the avatar nobody uses and evicting a random one.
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
