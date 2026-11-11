#include "AppPaths.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>

namespace synapsys::utils {

QString appDataDir() {
    // Resolved once: LocalVault alone asks for this several times per store operation.
    static const QString dir = [] {
        const QString local =
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        makePrivateDir(local);
        return local;
    }();

    return dir;
}

QString noteFilesDir() {
    return appDataDir() + QStringLiteral("/attachments/notes");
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
