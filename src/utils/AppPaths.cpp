#include "AppPaths.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace synapsys::utils {

namespace {
    /**
     * @brief Moves everything in @p from that @p to does not already have.
     *
     * Entry by entry, and skipping anything already present, because the two
     * directories can legitimately both hold data: a store written since the
     * move is in the new location while the rest is still in the old one, and
     * a whole-directory move would either fail or clobber the newer copy.
     * Skipping means the newer copy always wins and a second run is a no-op.
     *
     * A failure is reported and left alone rather than worked around. Roaming
     * and Local sit on the same volume, so a rename failing here means
     * something is wrong that quietly copying would only hide - and the user's
     * data is still where it was.
     */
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
        QDir().mkpath(local);

        const QString roaming =
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

        // Equal everywhere except Windows. Comparing rather than #ifdef-ing
        // means the migration is dead code on the platforms where it would be
        // a no-op, instead of code that only ever compiles on one of them.
        if (local != roaming && QFileInfo::exists(roaming))
            migrateStrandedData(roaming, local);

        return local;
    }();

    return dir;
}

} // namespace synapsys::utils
