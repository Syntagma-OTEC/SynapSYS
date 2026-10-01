#include "AppPaths.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

namespace synapsys::utils {

namespace {
    // Entry by entry, skipping anything already present: both directories can
    // legitimately hold data, and the newer copy has to win.
    void migrateStrandedData(const QString& from, const QString& to) {
        const QFileInfoList entries =
            QDir(from).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);

        for (const QFileInfo& entry : entries) {
            const QString target = to + QLatin1Char('/') + entry.fileName();
            if (QFileInfo::exists(target)) continue;

            if (!QDir().rename(entry.absoluteFilePath(), target)) {
                qWarning() << "AppPaths: could not move" << entry.absoluteFilePath()
                           << "to" << target << "- it stays where it is";
            }
        }
    }
}

QString appDataDir() {
    // Resolved once. The migration below must not run on every path lookup,
    // and LocalVault alone asks for this several times per store operation.
    static const QString dir = [] {
        const QString local =
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        makePrivateDir(local);

        const QString roaming =
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

        // Equal everywhere except Windows. Compared rather than #ifdef-ed so the
        // migration still compiles on every platform.
        if (local != roaming && QFileInfo::exists(roaming))
            migrateStrandedData(roaming, local);

        return local;
    }();

    return dir;
}

bool makePrivateDir(const QString& path) {
    if (path.isEmpty() || !QDir().mkpath(path)) return false;
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return true;
}

void makePrivateFile(const QString& path) {
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

} // namespace synapsys::utils
