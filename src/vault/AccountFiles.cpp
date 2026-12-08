#include "AccountFiles.h"
#include "src/model/PeerRef.h"
#include "src/platform/AppPaths.h"

#include <QFileInfo>
#include <QDateTime>
#include <QRegularExpression>
#include <algorithm>

using synapsys::utils::appDataDir;

namespace synapsys::network {

QString AccountFiles::dataDir() {
    return appDataDir();
}

bool AccountFiles::isAccountId(const QString& accountId) {
    // The server hands this out and it becomes part of file names here, and
    // of name filters and folders that get deleted: exactly what the server
    // makes, 32 upper-case hex digits, so nothing that means anything to a
    // path or a wildcard ever reaches the disk. One case only: the same id in
    // another case would name other files on a case-sensitive disk, and a
    // fresh vault would follow.
    // Never all zeros: that one is the personal notes' own (PersonalNotes::kNotesOwner). Handed out by a server,
    // its files would be the notebooks, and erasing that account would erase them.
    static const QRegularExpression shape(QStringLiteral("\\A[0-9A-F]{32}\\z"));
    static const QString reserved(32, QLatin1Char('0'));
    return accountId != reserved && shape.match(accountId).hasMatch();
}

bool AccountFiles::isPeerId(const QString& peerKey) {
    // A remote key starts with a letter and holds no '_' or '.', so file names still split.
    return peer::isKey(peerKey);
}

QString AccountFiles::deviceFile(const QString& prefix, const QString& accountId,
                               const QString& peerUserId, const QString& deviceId) {
    if (!isAccountId(accountId) || !isPeerId(peerUserId) || !model::ids::isDeviceId(deviceId)) return QString();
    return dataDir() + QLatin1Char('/') + prefix + accountId + QLatin1Char('_') + peerUserId
         + QLatin1Char('_') + deviceId + QStringLiteral(".json");
}

QString AccountFiles::accountFile(const QString& prefix, const QString& accountId, const QString& peerUserId) {
    if (!isAccountId(accountId)) return QString();
    if (peerUserId.isNull()) return dataDir() + QLatin1Char('/') + prefix + accountId + QStringLiteral(".json");
    if (!isPeerId(peerUserId)) return QString();
    return dataDir() + QLatin1Char('/') + prefix + accountId + QLatin1Char('_') + peerUserId + QStringLiteral(".json");
}

QString AccountFiles::accountFolder(const QString& sub, const QString& accountId) {
    if (!isAccountId(accountId)) return QString();
    return dataDir() + QLatin1Char('/') + sub + QLatin1Char('/') + accountId;
}

bool AccountFiles::insideDataDir(const QDir& dir) {
    // Resolved, links and all, before anything recursive is done there.
    const QString root = QDir(dataDir()).canonicalPath();
    const QString path = dir.canonicalPath();
    return !root.isEmpty() && !path.isEmpty() && path.startsWith(root + QLatin1Char('/'));
}

QStringList AccountFiles::sealedFilesFor(const QString& accountId) {
    QDir dir(dataDir());
    if (!dir.exists() || !isAccountId(accountId)) return {};

    // Every store is a file named "<what>_<account>.json", or with a peer
    // after the account; not the vault, whose wraps are not files' seals.
    QFileInfoList found = dir.entryInfoList({ QStringLiteral("*_%1.json").arg(accountId),
                                              QStringLiteral("*_%1_*.json").arg(accountId) }, QDir::Files);
    found.erase(std::remove_if(found.begin(), found.end(), [](const QFileInfo& f) {
        return f.fileName().startsWith(QLatin1String("dm_vault_"));
    }), found.end());

    // The GIF favourites are sealed under the key itself, in a folder of their own.
    const QDir gifs(accountFolder(QStringLiteral("gifs"), accountId));
    if (gifs.exists() && insideDataDir(gifs))
        found += gifs.entryInfoList({ QStringLiteral("*.json") }, QDir::Files);

    // The notes key, wrapped under each account's key that opens it.
    const QFileInfo notesKeys(dataDir() + QStringLiteral("/notes_keys.json"));
    if (notesKeys.exists()) found.append(notesKeys);

    // Oldest written first: what a store wrote lately it is likely to write
    // again soon, under the new key anyway.
    std::sort(found.begin(), found.end(), [](const QFileInfo& a, const QFileInfo& b) {
        return a.lastModified() < b.lastModified();
    });

    QStringList out;
    for (const QFileInfo& f : std::as_const(found)) out << f.absoluteFilePath();
    return out;
}

}
