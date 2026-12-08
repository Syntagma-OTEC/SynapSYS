/** @file AccountFiles.h @brief Where this device keeps an account's files, and the ids their names are made of. */
#pragma once

#include <QDir>
#include <QString>
#include <QStringList>

#include "src/model/Ids.h"

namespace synapsys::network {

    /** @brief Paths of an account's files under the data directory, built only from ids shaped like the server's. */
    class AccountFiles {
    public:
        /** @brief Directory the stores live in. @return Absolute path, created if it did not exist. */
        static QString dataDir();

        /** @return Whether @p accountId is exactly 32 hex digits, as the server makes them: it becomes part of file names, filters and folders deleted here. */
        static bool isAccountId(const QString& accountId);

        /** @return Whether @p peerKey names a DM peer: a decimal user id, or "r<serverTag>-<userId>" for someone on a linked server (PeerRef.h). */
        static bool isPeerId(const QString& peerKey);

        /** @return The file "<prefix><account>[_<peer>].json" under the data directory; empty when an id is not shaped like one. */
        static QString accountFile(const QString& prefix, const QString& accountId,
                                   const QString& peerUserId = QString());

        /** @return The file "<prefix><account>_<peer>_<device>.json", kept per device of a peer; empty when an id is not shaped like one. */
        static QString deviceFile(const QString& prefix, const QString& accountId,
                                  const QString& peerUserId, const QString& deviceId);

        /** @return The folder "<sub>/<account>" under the data directory; empty when the id is not shaped like one. */
        static QString accountFolder(const QString& sub, const QString& accountId);

        /** @return Whether @p dir, which must exist, resolves inside the data directory (never the directory itself). */
        static bool insideDataDir(const QDir& dir);

        /** @return Every file sealed under an account's master key, oldest written first: stores, GIF favourites, notes keyring; not the vault, nor DM attachments, which have keys of their own. */
        static QStringList sealedFilesFor(const QString& accountId);
    };

}
